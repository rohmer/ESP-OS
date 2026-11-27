"""Opt-in independent aiocoap peer; owns loopback sockets and child processes only."""
import argparse
import asyncio
from pathlib import Path
import socket
import sys


def unused_port():
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as probe:
        probe.bind(('127.0.0.1', 0))
        return probe.getsockname()[1]


async def main_async(args):
    if args.aiocoap_path:
        sys.path.insert(0, str(args.aiocoap_path.resolve()))
    import aiocoap
    from aiocoap import resource

    checks = 0
    port = unused_port()
    server = await asyncio.create_subprocess_exec(str(args.executable), 'server', str(port), '127.0.0.1',
                                                stdout=asyncio.subprocess.PIPE, stderr=asyncio.subprocess.PIPE)
    context = None
    try:
        ready = await asyncio.wait_for(server.stdout.readline(), 10)
        assert b'COAP_SERVER_READY' in ready, ready
        context = await aiocoap.Context.create_client_context(transports=['simple6'])
        uri = f'coap://127.0.0.1:{port}'
        for method, path, payload, expected_code, expected_payload in [
            (aiocoap.GET, '/hello', b'', aiocoap.CONTENT, b'Hello from ESP-OS'),
            (aiocoap.POST, '/echo', bytes([0, 128, 255, 10, 13]), aiocoap.CHANGED, bytes([0, 128, 255, 10, 13])),
            (aiocoap.PUT, '/echo', b'put-value', aiocoap.CHANGED, b'put-value'),
            (aiocoap.DELETE, '/echo', b'', aiocoap.DELETED, b''),
            (aiocoap.GET, '/missing', b'', aiocoap.NOT_FOUND, b'Resource not found'),
            (aiocoap.GET, '/.well-known/core', b'', aiocoap.CONTENT, b'</hello>;ct=0,</echo>;ct=42'),
        ]:
            reply = await asyncio.wait_for(context.request(aiocoap.Message(code=method, uri=uri + path, payload=payload)).response, 5)
            assert reply.code == expected_code and reply.payload == expected_payload, reply
            checks += 1
        reply = await asyncio.wait_for(context.request(aiocoap.Message(code=aiocoap.GET, mtype=aiocoap.NON, uri=uri+'/hello')).response, 5)
        assert reply.mtype == aiocoap.NON and reply.payload == b'Hello from ESP-OS'
        checks += 1
        loop = asyncio.get_running_loop()
        raw = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        raw.setblocking(False)
        raw.bind(('127.0.0.1', 0))
        try:
            request = aiocoap.Message(code=aiocoap.POST, mtype=aiocoap.CON, mid=0x4242, token=b'dup',
                                     uri=uri+'/echo', payload=b'first-operation')
            packet = request.encode()
            await loop.sock_sendto(raw, packet, ('127.0.0.1', port))
            first, _ = await asyncio.wait_for(loop.sock_recvfrom(raw, 2048), 3)
            await loop.sock_sendto(raw, packet, ('127.0.0.1', port))
            second, _ = await asyncio.wait_for(loop.sock_recvfrom(raw, 2048), 3)
            assert first == second
            request.payload = b'changed-operation'
            await loop.sock_sendto(raw, request.encode(), ('127.0.0.1', port))
            third, _ = await asyncio.wait_for(loop.sock_recvfrom(raw, 2048), 3)
            assert third == first and aiocoap.Message.decode(third).payload == b'first-operation'
            checks += 2
            # Well-formed GET with unsupported critical option 9 -> 4.02.
            await loop.sock_sendto(raw, bytes.fromhex('410145677890'), ('127.0.0.1', port))
            data, _ = await asyncio.wait_for(loop.sock_recvfrom(raw, 2048), 3)
            assert aiocoap.Message.decode(data).code == aiocoap.BAD_OPTION
            checks += 1
            # Empty CON is a ping and must receive an empty matching Reset.
            await loop.sock_sendto(raw, bytes.fromhex('40001234'), ('127.0.0.1', port))
            data, _ = await asyncio.wait_for(loop.sock_recvfrom(raw, 2048), 3)
            assert data == bytes.fromhex('70001234')
            checks += 1
        finally:
            raw.close()
    finally:
        if context is not None:
            await context.shutdown()
        if server.returncode is None:
            server.terminate()
        try:
            stdout, stderr = await asyncio.wait_for(server.communicate(), 5)
        except asyncio.TimeoutError:
            server.kill()
            stdout, stderr = await server.communicate()
        assert b'AddressSanitizer' not in stderr and b'runtime error:' not in stderr, stderr.decode(errors='replace')

    class Hello(resource.Resource):
        async def render_get(self, request):
            return aiocoap.Message(code=aiocoap.CONTENT, payload=b'Independent aiocoap peer', content_format=0)

    class Echo(resource.Resource):
        async def render_post(self, request):
            return aiocoap.Message(code=aiocoap.CHANGED, payload=request.payload)

        async def render_put(self, request):
            return aiocoap.Message(code=aiocoap.CHANGED, payload=request.payload)

        async def render_delete(self, request):
            return aiocoap.Message(code=aiocoap.DELETED)

    class Slow(resource.Resource):
        async def render_get(self, request):
            await asyncio.sleep(0.5) # Triggers independent server's empty ACK / separate CON response.
            return aiocoap.Message(code=aiocoap.CONTENT, payload=b'separate-response')

    site = resource.Site()
    site.add_resource(['hello'], Hello())
    site.add_resource(['echo'], Echo())
    site.add_resource(['slow'], Slow())
    port = unused_port()
    independent = await aiocoap.Context.create_server_context(site, bind=('127.0.0.1', port), transports=['simplesocketserver'])
    try:
        for method, path, payload, expected_status, expected_payload in [
            ('GET', '/hello', '', b'2.05', b'Independent aiocoap peer'),
            ('POST', '/echo', 'from-cpp', b'2.04', b'from-cpp'),
            ('PUT', '/echo', 'updated', b'2.04', b'updated'),
            ('DELETE', '/echo', '', b'2.02', b''),
            ('GET', '/slow', '', b'2.05', b'separate-response'),
        ]:
            child = await asyncio.create_subprocess_exec(str(args.executable), 'client', '127.0.0.1', str(port), method, path, payload,
                                                        stdout=asyncio.subprocess.PIPE, stderr=asyncio.subprocess.PIPE)
            try:
                output, errors = await asyncio.wait_for(child.communicate(), 20)
            finally:
                if child.returncode is None:
                    child.kill()
                    await child.wait()
            assert child.returncode == 0, (method, path, child.returncode, output, errors)
            assert expected_status in output and expected_payload in output, output
            checks += 1
    finally:
        await independent.shutdown()
    print(f'COAP_INTEROP_OK independent=aiocoap checks={checks} owned_children_stopped=True')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('executable', type=Path)
    parser.add_argument('--aiocoap-path', type=Path)
    asyncio.run(main_async(parser.parse_args()))
