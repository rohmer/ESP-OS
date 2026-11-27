"""Opt-in DTLS/PSK and bootstrap tests against independent Eclipse Leshan.

All listeners use IPv4 loopback. Test credentials stay in owned test files;
request bodies containing credentials are omitted from transcripts. Starts and
stops only owned Java/client processes, with no downloads or system services.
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

from leshan_interop_test import node, stop, unused_port
from wire_interop_test import packet


class Server:
    def __init__(self, java, jar, output, used, bootstrap=False):
        self.output = output
        output.mkdir(parents=True, exist_ok=True)
        self.transcript = []
        self.process = None
        self.log = (output / 'server.log').open('wb')
        plain = unused_port(socket.SOCK_DGRAM, used)
        self.secure = unused_port(socket.SOCK_DGRAM, used)
        web = unused_port(socket.SOCK_STREAM, used)
        self.base = f'http://127.0.0.1:{web}'
        command = [str(java.resolve()), '-Xms32m', '-Xmx192m', '-jar', str(jar.resolve()),
                   '--coap-host=127.0.0.1', f'--coap-port={plain}',
                   '--coaps-host=127.0.0.1', f'--coaps-port={self.secure}',
                   '--web-host=127.0.0.1', f'--web-port={web}', '--disable-oscore']
        if not bootstrap:
            java_udp = unused_port(socket.SOCK_DGRAM, used)
            tcp, tls = (unused_port(socket.SOCK_STREAM, used) for _ in range(2))
            command += ['--java-coap-host=127.0.0.1', f'--java-coap-port={java_udp}',
                        '--java-coap-tcp-host=127.0.0.1', f'--java-coap-tcp-port={tcp}',
                        '--java-coaps-tcp-host=127.0.0.2', f'--java-coaps-tcp-port={tls}',
                        f'--models-folder={Path(__file__).resolve().parent / "models"}']
        (output / 'command.json').write_text(json.dumps(command, indent=2) + '\n')
        try:
            self.process = subprocess.Popen(command, cwd=output, stdin=subprocess.DEVNULL,
                                            stdout=self.log, stderr=subprocess.STDOUT)
            until = time.monotonic() + 30
            while True:
                assert self.process.poll() is None, f'Leshan exited; inspect {output}/server.log'
                try:
                    self.request('/api/bootstrap' if bootstrap else '/api/clients', private=bootstrap)
                    break
                except (urllib.error.URLError, TimeoutError):
                    assert time.monotonic() < until, 'Leshan startup timeout'
                    time.sleep(0.1)
        except BaseException:
            self.close()
            raise

    def request(self, path, method='GET', body=None, private=False):
        req = urllib.request.Request(self.base + path, method=method,
            data=None if body is None else json.dumps(body).encode(),
            headers={'Content-Type': 'application/json'})
        with urllib.request.urlopen(req, timeout=6) as response:
            raw = response.read()
            value = json.loads(raw) if raw else None
        self.transcript.append({'method': method, 'path': path,
                                'response': '<credential response omitted>' if private else value})
        return value

    def psk(self, endpoint, identity, key):
        self.request('/api/security/clients', 'PUT', {'endpoint': endpoint,
            'tls': {'mode': 'psk', 'details': {'identity': identity, 'key': key.hex()}}}, private=True)

    def close(self):
        stop(self.process)
        self.log.close()
        (self.output / 'http-transcript.json').write_text(json.dumps(self.transcript, indent=2) + '\n')


def credential_file(path, identity, key):
    content = f'identity_hex={identity.encode().hex()}\nkey_hex={key.hex()}\n'
    descriptor = os.open(path, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600)
    with os.fdopen(descriptor, 'w') as output:
        output.write(content)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('example', type=Path)
    parser.add_argument('--java', type=Path, required=True)
    parser.add_argument('--server-jar', type=Path, required=True)
    parser.add_argument('--bootstrap-jar', type=Path, required=True)
    parser.add_argument('--output-dir', type=Path, required=True)
    args = parser.parse_args()
    output = args.output_dir.resolve() / f'run-{os.getpid()}-{time.time_ns()}'
    output.mkdir(parents=True)
    used, children, logs, checks = set(), [], [], []
    management = bootstrap = None
    # Public deterministic test-only keys. They are different for bootstrap and
    # management and must never be used as real device credentials.
    management_key, bootstrap_key = bytes(range(16, 32)), bytes(range(16))
    endpoints = {name: f'espos-{name}-{os.getpid()}' for name in ('psk', 'bootstrap', 'wrong-key', 'wrong-id')}
    management_id, bootstrap_id = f'espos-mgmt-{os.getpid()}', f'espos-factory-{os.getpid()}'
    credentials = output / 'management-credentials.txt'
    factory = output / 'factory-credentials.txt'
    credential_file(credentials, management_id, management_key)
    credential_file(factory, bootstrap_id, bootstrap_key)

    def launch(name, arguments):
        log = (output / f'{name}.log').open('wb')
        logs.append(log)
        process = subprocess.Popen([str(args.example.resolve())] + arguments,
            cwd=output, stdin=subprocess.DEVNULL, stdout=log, stderr=subprocess.STDOUT)
        children.append(process)
        return process

    def await_registration(process, endpoint):
        until = time.monotonic() + 20
        while time.monotonic() < until:
            registrations = management.request('/api/clients')
            for registration in registrations:
                if registration.get('endpoint') == endpoint:
                    assert registration['secure'] is True, registration
                    return registration
            assert process.poll() is None, f'Client exited before registering {endpoint}'
            time.sleep(0.05)
        raise AssertionError(f'No secure registration for {endpoint}')

    def read(endpoint, expected):
        response = management.request(f'/api/clients/{endpoint}/10250/0/0?format=TLV')
        assert response['success'] and int(node(response)['value']) == expected, response
        return node(response)

    def complete(process, name):
        assert process.wait(timeout=12) == 0, f'Client failed; inspect {name}.log'
        assert 'LWM2M_SECURE_EXAMPLE_OK' in (output / f'{name}.log').read_text(errors='replace')

    try:
        management = Server(args.java, args.server_jar, output / 'management', used)
        for name in ('psk', 'bootstrap', 'wrong-key', 'wrong-id'):
            # Separate identities prevent an independent server's security store
            # uniqueness checks from conflating concurrent endpoint accounts.
            identity = management_id if name == 'psk' else f'{management_id}-{name}'
            management.psk(endpoints[name], identity, management_key)
        process = launch('preprovisioned', ['psk', '127.0.0.1', str(management.secure), endpoints['psk'], str(credentials), '4'])
        registration = await_registration(process, endpoints['psk'])
        current = read(endpoints['psk'], 7)
        checks.append('authenticated_dtls_registration_and_tlv_read')
        replacement = dict(current)
        replacement['value'] = '42'
        result = management.request(f'/api/clients/{endpoints["psk"]}/10250/0/0?format=TLV', 'PUT', replacement)
        assert result['success'], result
        read(endpoints['psk'], 42)
        result = management.request(f'/api/clients/{endpoints["psk"]}/10250/0/2', 'POST')
        assert result['success'], result
        read(endpoints['psk'], 43)
        checks.append('encrypted_write_execute_and_readback')
        host, port = registration['address'].rsplit(':', 1)
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as rogue:
            rogue.sendto(packet(2, 321, b'rogue', [(11, b'10250'), (11, b'0'), (11, b'2')]), (host, int(port)))
        time.sleep(0.05)
        read(endpoints['psk'], 43)
        checks.append('plaintext_injection_cannot_execute')
        complete(process, 'preprovisioned')

        for name in ('wrong-key', 'wrong-id'):
            identity = f'{management_id}-{name}' if name == 'wrong-key' else 'unknown-identity'
            key = bytes([255] * 16) if name == 'wrong-key' else management_key
            path = output / f'{name}-credentials.txt'
            credential_file(path, identity, key)
            process = launch(name, ['psk', '127.0.0.1', str(management.secure), endpoints[name], str(path), '1'])
            assert process.wait(timeout=8) != 0
            assert endpoints[name] not in json.dumps(management.request('/api/clients'))
            assert 'LWM2M_SECURE_REGISTERED' not in (output / f'{name}.log').read_text(errors='replace')
            checks.append(f'{name}_fails_without_registration_or_fallback')

        bootstrap = Server(args.java, args.bootstrap_jar, output / 'bootstrap', used, bootstrap=True)
        bootstrap.psk(endpoints['bootstrap'], bootstrap_id, bootstrap_key)
        provisioned_identity = f'{management_id}-bootstrap'
        profile = {'autoIdForSecurityObject': False, 'toDelete': ['/'], 'security': {'1': {
            'uri': f'coaps://127.0.0.1:{management.secure}', 'bootstrapServer': False,
            'securityMode': 'PSK', 'publicKeyOrId': list(provisioned_identity.encode()),
            'serverPublicKey': [], 'secretKey': list(management_key), 'serverId': 123,
            'smsSecurityMode': None, 'smsBindingKeyParam': None, 'smsBindingKeySecret': None,
            'serverSmsNumber': None, 'clientOldOffTime': 0, 'bootstrapServerAccountTimeout': 0}},
            'servers': {'0': {'shortId': 123, 'lifetime': 300, 'defaultMinPeriod': 0,
                'defaultMaxPeriod': None, 'disableTimeout': None, 'notifIfDisabled': False, 'binding': 'U'}}}
        bootstrap.request('/api/bootstrap/' + endpoints['bootstrap'], 'POST', profile, private=True)
        store = output / 'management-profile.bin'
        process = launch('bootstrap', ['bootstrap', '127.0.0.1', str(bootstrap.secure), endpoints['bootstrap'], str(factory), str(store), '3'])
        await_registration(process, endpoints['bootstrap'])
        read(endpoints['bootstrap'], 7)
        assert store.is_file() and 32 <= store.stat().st_size <= 512
        denied = management.request(f'/api/clients/{endpoints["bootstrap"]}/0/1/5?format=OPAQUE')
        assert not denied['success'] and 'UNAUTHORIZED' in json.dumps(denied).upper(), denied
        checks.append('dtls_bootstrap_delete_write_finish_secure_handoff_and_security_denial')
        complete(process, 'bootstrap')
        # Kill the bootstrap server before restarting: restore must use the saved
        # management account, not bootstrap or an unencrypted fallback.
        bootstrap.close()
        bootstrap_stopped = bootstrap.process.poll() is not None
        bootstrap = None
        process = launch('resume', ['resume', endpoints['bootstrap'], str(store), '2'])
        await_registration(process, endpoints['bootstrap'])
        read(endpoints['bootstrap'], 7)
        complete(process, 'resume')
        checks.append('durable_restore_with_bootstrap_server_stopped')
        corrupted = output / 'corrupt-profile.bin'
        data = bytearray(store.read_bytes())
        data[-1] ^= 1
        corrupted.write_bytes(data)
        process = launch('corrupt-store', ['resume', endpoints['bootstrap'], str(corrupted), '1'])
        assert process.wait(timeout=4) != 0
        assert endpoints['bootstrap'] not in json.dumps(management.request('/api/clients'))
        checks.append('corrupt_store_fails_closed')
        record = {'passed': len(checks), 'checks': checks, 'listeners': 'IPv4 loopback only',
                  'bootstrap_server_stopped_before_restore': bootstrap_stopped,
                  'management_server': 'Eclipse Leshan 2.0.0-M18', 'bootstrap_server': 'Eclipse Leshan 2.0.0-M18'}
    finally:
        for process in children:
            stop(process)
        for log in logs:
            log.close()
        if bootstrap is not None:
            bootstrap.close()
        if management is not None:
            management.close()
    record['owned_clients_stopped'] = all(process.poll() is not None for process in children)
    record['owned_servers_stopped'] = management.process.poll() is not None
    for path in output.glob('*.log'):
        text = path.read_text(errors='replace')
        assert management_key.hex() not in text and bootstrap_key.hex() not in text, 'Credential leaked into client log'
    (output / 'results.json').write_text(json.dumps(record, indent=2) + '\n')
    (args.output_dir / 'latest-results.json').write_text(json.dumps({'run': str(output), **record}, indent=2) + '\n')
    print(f'LWM2M_SECURE_LESHAN_OK checks={len(checks)} owned_processes_stopped=true')


if __name__ == '__main__':
    main()
