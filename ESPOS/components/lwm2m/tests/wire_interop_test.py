"""Independent loopback CoAP peer for the actual native LwM2M example.

Uses Python standard-library sockets and literal wire encoding, not the ESP-OS
or Wakaama codecs. Starts/stops only its own client. No public server contacted.
"""
import argparse
import json
from pathlib import Path
import socket
import struct
import subprocess
import time


def nibble(value):
    if value < 13:
        return value, b''
    if value < 269:
        return 13, bytes([value - 13])
    if value < 65805:
        return 14, struct.pack('!H', value - 269)
    raise ValueError('option too large')


def packet(code, mid, token=b'', options=(), payload=b'', kind=0):
    result = bytearray([0x40 | kind << 4 | len(token), code])
    result += struct.pack('!H', mid) + token
    previous = 0
    for number, value in sorted(options, key=lambda item: item[0]):
        delta, extra_delta = nibble(number - previous)
        length, extra_length = nibble(len(value))
        result += bytes([delta << 4 | length]) + extra_delta + extra_length + value
        previous = number
    if payload:
        result += b'\xff' + payload
    return bytes(result)


def decode(data):
    assert len(data) >= 4 and data[0] >> 6 == 1 and data[0] & 15 <= 8
    size = data[0] & 15
    assert len(data) >= 4 + size
    result = {'type': data[0] >> 4 & 3, 'code': data[1], 'mid': int.from_bytes(data[2:4], 'big'),
              'token': data[4:4 + size], 'options': [], 'payload': b''}
    offset, number = 4 + size, 0

    def extended(value):
        nonlocal offset
        if value < 13:
            return value
        assert value < 15
        width = 1 if value == 13 else 2
        assert offset + width <= len(data)
        value = int.from_bytes(data[offset:offset + width], 'big') + (13 if width == 1 else 269)
        offset += width
        return value

    while offset < len(data):
        head = data[offset]
        offset += 1
        if head == 255:
            assert offset < len(data)
            result['payload'] = data[offset:]
            break
        number += extended(head >> 4)
        length = extended(head & 15)
        assert offset + length <= len(data)
        result['options'].append((number, data[offset:offset + length]))
        offset += length
    return result


def uint(value):
    return value.to_bytes((value.bit_length() + 7) // 8, 'big')


def values(message, option):
    return [value for number, value in message['options'] if number == option]


def tlv(data):
    result, offset = {}, 0
    while offset < len(data):
        head = data[offset]
        offset += 1
        width = 2 if head & 32 else 1
        assert offset + width <= len(data)
        resource = int.from_bytes(data[offset:offset + width], 'big')
        offset += width
        length_width = head >> 3 & 3
        if length_width:
            assert offset + length_width <= len(data)
            length = int.from_bytes(data[offset:offset + length_width], 'big')
            offset += length_width
        else:
            length = head & 7
        assert head >> 6 == 3 and offset + length <= len(data)
        result[resource] = data[offset:offset + length]
        offset += length
    return result


class Peer:
    def __init__(self, sock):
        self.sock = sock
        self.address = None
        self.next_mid = 1000
        self.registrations = self.updates = self.deletions = 0
        self.notifications = []
        self.initial_registration = None
        self.last_request = b''

    def receive(self, timeout=2):
        self.sock.settimeout(timeout)
        data, source = self.sock.recvfrom(65535)
        message = decode(data)
        if self.address is None:
            self.address = source
        assert source == self.address
        if message['code'] in (2, 4):
            path = b'/'.join(values(message, 11))
            if message['code'] == 4:
                assert path == b'rd/fixture'
                code, options = 66, []
                self.deletions += 1
            elif path == b'rd':
                self.initial_registration = message
                code, options = 65, [(8, b'rd'), (8, b'fixture')]
                self.registrations += 1
            else:
                assert path == b'rd/fixture', path
                code, options = 68, []
                self.updates += 1
            self.sock.sendto(packet(code, message['mid'], message['token'], options, kind=2), source)
            return None
        if message['type'] == 0 and message['code'] >= 64:
            self.sock.sendto(packet(0, message['mid'], kind=2), source)
        return message

    def request(self, method, path, payload=b'', options=(), expected=69, token=None):
        self.next_mid += 1
        token = token if token is not None else struct.pack('!H', self.next_mid)
        options = list(options)
        if method == 1 and not any(number == 17 for number, _ in options):
            options.append((17, b'')) # Explicit plain-text representation.
        options += [(11, item.encode()) for item in path.strip('/').split('/')]
        self.last_request = packet(method, self.next_mid, token, options, payload)
        self.sock.sendto(self.last_request, self.address)
        deadline = time.monotonic() + 2.5
        while time.monotonic() < deadline:
            response = self.receive(max(0.01, deadline - time.monotonic()))
            if response is None:
                continue
            if response['token'] == token and (response['type'] != 2 or response['mid'] == self.next_mid) and not (response['type'] != 2 and values(response, 6)):
                assert response['code'] == expected, (path, expected, response)
                return response
            if values(response, 6):
                self.notifications.append(response)
        raise AssertionError(f'No response for {method} {path}')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('example', type=Path)
    parser.add_argument('--output-dir', type=Path, required=True)
    args = parser.parse_args()
    args.output_dir.mkdir(parents=True, exist_ok=True)
    checks = []
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sock, (args.output_dir / 'client.log').open('wb') as log:
        sock.bind(('127.0.0.1', 0))
        peer = Peer(sock)
        process = subprocess.Popen([str(args.example.resolve()), '127.0.0.1', str(sock.getsockname()[1]), 'espos-wire-test', '6'],
                                   stdout=log, stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL)
        try:
            until = time.monotonic() + 3
            while peer.registrations == 0 and time.monotonic() < until:
                peer.receive()
            registration = peer.initial_registration
            assert registration is not None
            queries = values(registration, 15)
            assert b'ep=espos-wire-test' in queries and b'lwm2m=1.0' in queries and b'b=U' in queries
            assert b'lt=300' in queries
            for object_path in (b'</1/0>', b'</3/0>', b'</10250/0>'):
                assert object_path in registration['payload']
            assert b'</0/' not in registration['payload']
            checks.append('registration_parameters_and_objects')
            peer.request(1, '/0/0/0', expected=129)
            assert peer.request(1, '/3/0/0')['payload'] == b'ESP-OS'
            checks.append('mandatory_device_and_security_access')
            for resource, expected in ((0, b'7'), (1, b'ESP-OS'), (3, b'1'), (4, b'23.5')):
                assert peer.request(1, f'/10250/0/{resource}')['payload'] == expected
            assert peer.request(1, '/10250/0/5', options=[(17, uint(42))])['payload'] == b'\1\2\3'
            checks.append('five_read_types')
            instance = peer.request(1, '/10250/0', options=[(17, uint(11542))])
            fields = tlv(instance['payload'])
            assert set(fields) == {0, 1, 3, 4, 5} and int.from_bytes(fields[0], 'big', signed=True) == 7
            checks.append('tlv_instance_read')
            discovered = peer.request(1, '/10250/0', options=[(17, uint(40))])
            assert b'</10250/0/0>' in discovered['payload'] and b'</10250/0/2>' in discovered['payload']
            checks.append('resource_discovery')
            for resource, body, content_format in ((0, b'42', 0), (1, b'loopback', 0), (3, b'0', 0),
                                                    (4, b'26.5', 0), (5, b'\0\xff', 42)):
                peer.request(3, f'/10250/0/{resource}', body, [(12, uint(content_format))], expected=68)
                assert peer.request(1, f'/10250/0/{resource}', options=[(17, uint(content_format))])['payload'] == body
            checks.append('five_write_types_and_readback')
            peer.request(3, '/10250/0/0', b'-1', [(12, b'')], expected=128)
            assert peer.request(1, '/10250/0/0')['payload'] == b'42'
            executed = peer.request(2, '/10250/0/2', expected=68)
            peer.sock.sendto(peer.last_request, peer.address)
            duplicate = None
            while duplicate is None:
                duplicate = peer.receive()
            assert duplicate == executed
            assert peer.request(1, '/10250/0/0')['payload'] == b'43'
            checks.append('validation_and_execute')
            checks.append('duplicate_execute_exactly_once')
            observed = peer.request(1, '/10250/0/0', options=[(6, b'')])
            assert values(observed, 6) and observed['payload'] == b'43'
            peer.request(3, '/10250/0/0', b'44', [(12, b'')], expected=68)
            until = time.monotonic() + 2.5
            while not any(item['token'] == observed['token'] and item['payload'] == b'44' for item in peer.notifications):
                assert time.monotonic() < until, peer.notifications
                notification = peer.receive(max(0.01, until - time.monotonic()))
                if notification is not None:
                    peer.notifications.append(notification)
            cancelled = peer.request(1, '/10250/0/0', options=[(6, b'\1')], token=observed['token'])
            assert not values(cancelled, 6)
            checks.append('observe_change_notification')
            peer.request(1, '/10250/0/65534', expected=132)
            checks.append('unknown_resource')
            # A different UDP source must not acquire the configured server's rights.
            with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as other:
                other.bind(('127.0.0.1', 0))
                other.sendto(packet(3, 321, b'x', [(11, b'10250'), (11, b'0'), (11, b'0'), (12, b'')], b'99'), peer.address)
                other.settimeout(0.1)
                try:
                    other.recvfrom(2048)
                    raise AssertionError('Unexpected response to unconfigured peer')
                except socket.timeout:
                    pass
            assert peer.request(1, '/10250/0/0')['payload'] == b'44'
            checks.append('unconfigured_peer_ignored')
            until = time.monotonic() + 8
            while process.poll() is None and time.monotonic() < until:
                try:
                    peer.receive(0.2)
                except socket.timeout:
                    pass
            assert process.wait(timeout=2) == 0
            assert peer.updates >= 1 and peer.deletions == 1
            checks.append('registration_update_and_acknowledged_deregister')
        finally:
            if process.poll() is None:
                process.terminate()
                try:
                    process.wait(timeout=3)
                except subprocess.TimeoutExpired:
                    process.kill()
                    process.wait(timeout=3)
    output = (args.output_dir / 'client.log').read_text(errors='replace')
    assert 'LWM2M_EXAMPLE_OK' in output, output
    record = {'checks': checks, 'passed': len(checks), 'registrations': peer.registrations,
              'updates': peer.updates, 'deregistrations': peer.deletions, 'owned_client_stopped': process.poll() is not None}
    (args.output_dir / 'results.json').write_text(json.dumps(record, indent=2) + '\n')
    print(f'LWM2M_WIRE_OK checks={len(checks)} owned_client_stopped=true')


if __name__ == '__main__':
    main()
