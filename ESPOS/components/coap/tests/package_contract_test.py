"""Validate library metadata, public entry points and shipped local doc links."""
import json
from pathlib import Path
import re


def main():
    component = Path(__file__).resolve().parents[1]
    metadata = json.loads((component / 'SPECIFICATION.json').read_text(encoding='utf-8'))
    assert metadata['protocol'] == 'CoAP over UDP (RFC 7252)'
    assert metadata['implementation'].startswith('Original ESP-OS')
    assert all(reference['url'].startswith('https://') for reference in metadata['references'])
    assert 'MIT License' in (component / 'LICENSE.md').read_text(encoding='utf-8')
    for name in ('Coap.h', 'coap/Types.h', 'coap/Codec.h', 'coap/Client.h', 'coap/Server.h', 'coap/UdpTransport.h'):
        assert (component / 'include' / name).is_file()
    visited, links = set(), 0

    def visit(document):
        nonlocal links
        document = document.resolve()
        if document in visited:
            return
        visited.add(document)
        for target in re.findall(r'\[[^\]]+\]\(([^)]+)\)', document.read_text(encoding='utf-8')):
            if '://' in target or target.startswith('#'):
                continue
            path = (document.parent / target.split('#', 1)[0]).resolve()
            assert path.exists(), (document, target)
            links += 1
            if path.suffix == '.md':
                visit(path)
    visit(component / 'README.md')
    visit(component / 'tests/README.md')
    print(f'COAP_PACKAGE_OK links={links} documents={len(visited)} license=MIT')


if __name__ == '__main__':
    main()
