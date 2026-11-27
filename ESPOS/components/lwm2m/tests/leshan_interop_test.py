"""Opt-in interoperability with an independently supplied Eclipse Leshan server.

All server listeners bind IPv4 loopback, all ports are test-selected, and only
owned children are stopped. No dependencies are downloaded or installed.
"""
import argparse
import json
import os
from pathlib import Path
import socket
import subprocess
import time
import urllib.error
import urllib.request


def stop(process):
    if process is not None and process.poll() is None:
        process.terminate()
        try:
            process.wait(timeout=5)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait(timeout=5)


def unused_port(kind, used):
    while True:
        with socket.socket(socket.AF_INET, kind) as sock:
            sock.bind(('127.0.0.1', 0))
            value = sock.getsockname()[1]
        if value not in used:
            used.add(value)
            return value


def node(response):
    if isinstance(response, dict):
        if 'id' in response and 'value' in response:
            return response
        for value in response.values():
            found = node(value)
            if found is not None:
                return found
    elif isinstance(response, list):
        for value in response:
            found = node(value)
            if found is not None:
                return found
    return None


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('example', type=Path)
    parser.add_argument('--java', type=Path, required=True)
    parser.add_argument('--jar', type=Path, required=True)
    parser.add_argument('--output-dir', type=Path, required=True)
    args = parser.parse_args()
    output = args.output_dir.resolve()
    output.mkdir(parents=True, exist_ok=True)
    used = set()
    udp, dtls, java_udp = (unused_port(socket.SOCK_DGRAM, used) for _ in range(3))
    tcp, tls, web = (unused_port(socket.SOCK_STREAM, used) for _ in range(3))
    command = [str(args.java.resolve()), '-Xms32m', '-Xmx192m', '-jar', str(args.jar.resolve()),
        '--coap-host=127.0.0.1', f'--coap-port={udp}',
        '--coaps-host=127.0.0.1', f'--coaps-port={dtls}',
        '--java-coap-host=127.0.0.1', f'--java-coap-port={java_udp}',
        '--java-coap-tcp-host=127.0.0.1', f'--java-coap-tcp-port={tcp}',
        # M18 uses the plain TCP port when an explicit TLS address is supplied.
        # A separate loopback alias avoids that upstream demo bind collision.
        '--java-coaps-tcp-host=127.0.0.2', f'--java-coaps-tcp-port={tls}',
        '--web-host=127.0.0.1', f'--web-port={web}', '--disable-oscore',
        f'--models-folder={Path(__file__).resolve().parent / "models"}']
    endpoint = f'espos-leshan-{os.getpid()}'
    base = f'http://127.0.0.1:{web}/api/clients'
    transcript, checks = [], []

    def request(path='', method='GET', body=None):
        data = None if body is None else json.dumps(body).encode()
        req = urllib.request.Request(base + path, data=data, method=method,
                                     headers={'Content-Type': 'application/json'})
        with urllib.request.urlopen(req, timeout=6) as response:
            raw = response.read()
            result = json.loads(raw) if raw else None
        transcript.append({'method': method, 'path': path, 'response': result})
        return result

    server = client = None
    (output / 'server-command.json').write_text(json.dumps(command, indent=2) + '\n')
    with (output / 'server.log').open('wb') as server_log, (output / 'client.log').open('wb') as client_log:
        try:
            server = subprocess.Popen(command, cwd=output, stdin=subprocess.DEVNULL,
                                      stdout=server_log, stderr=subprocess.STDOUT)
            until = time.monotonic() + 30
            while True:
                assert server.poll() is None, 'Leshan exited; inspect server.log'
                try:
                    request()
                    break
                except (urllib.error.URLError, TimeoutError):
                    assert time.monotonic() < until, 'Leshan HTTP startup timeout'
                    time.sleep(0.1)
            client = subprocess.Popen([str(args.example.resolve()), '127.0.0.1', str(udp), endpoint, '8'],
                                      cwd=output, stdin=subprocess.DEVNULL, stdout=client_log, stderr=subprocess.STDOUT)
            until = time.monotonic() + 4
            while endpoint not in json.dumps(request()):
                assert client.poll() is None and time.monotonic() < until, 'registration timeout'
                time.sleep(0.05)
            checks.append('independent_server_registration')
            target = '/' + endpoint
            manufacturer = request(target + '/3/0/0?format=TEXT')
            assert node(manufacturer)['value'] == 'ESP-OS', manufacturer
            checks.append('mandatory_device_read')
            counter = request(target + '/10250/0/0?format=TLV')
            counter_node = node(counter)
            assert int(counter_node['value']) == 7, counter
            checks.append('tlv_counter_read')
            replacement = dict(counter_node)
            replacement['value'] = '42' # Leshan encodes int64 values as JSON strings.
            request(target + '/10250/0/0?format=TLV', 'PUT', replacement)
            assert int(node(request(target + '/10250/0/0?format=TLV'))['value']) == 42
            checks.append('tlv_write_and_readback')
            request(target + '/10250/0/2', 'POST')
            assert int(node(request(target + '/10250/0/0?format=TLV'))['value']) == 43
            checks.append('execute_and_readback')
            discovery = request(target + '/10250/0/discover')
            assert '10250/0/2' in json.dumps(discovery), discovery
            checks.append('discover')
            observed = request(target + '/10250/0/0/observe?format=TLV', 'POST')
            assert int(node(observed)['value']) == 43, observed
            request(target + '/10250/0/0/observe?active=true', 'DELETE')
            checks.append('observe_setup_and_cancel')
            denied = request(target + '/0/0/0?format=TEXT')
            assert 'UNAUTHORIZED' in json.dumps(denied).upper() or '4.01' in json.dumps(denied), denied
            checks.append('security_object_denied')
            assert client.wait(timeout=12) == 0
            assert endpoint not in json.dumps(request())
            checks.append('acknowledged_deregister')
        finally:
            stop(client)
            stop(server)
            (output / 'http-transcript.json').write_text(json.dumps(transcript, indent=2) + '\n')
    text = (output / 'client.log').read_text(errors='replace')
    assert 'LWM2M_EXAMPLE_OK' in text, text
    record = {'checks': checks, 'passed': len(checks), 'server': 'Eclipse Leshan',
              'listeners': 'IPv4 loopback only (127.0.0.1 and 127.0.0.2)', 'owned_server_stopped': server.poll() is not None,
              'owned_client_stopped': client.poll() is not None}
    (output / 'results.json').write_text(json.dumps(record, indent=2) + '\n')
    print(f'LWM2M_LESHAN_OK checks={len(checks)} owned_processes_stopped=true')


if __name__ == '__main__':
    main()
