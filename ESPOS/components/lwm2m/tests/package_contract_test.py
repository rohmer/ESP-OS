"""Verify original Wakaama/TLS source inventories, integration headers and docs."""
import hashlib
import json
from pathlib import Path
import re


def main():
    component = Path(__file__).resolve().parents[1]
    upstream = json.loads((component / 'UPSTREAM.json').read_text())
    count = 0
    for library in upstream['libraries']:
        assert len(library['commit']) == 40 and len(library['archive_sha256']) == 64
        directory = component / library['directory']
        assert directory.resolve().is_relative_to(component.resolve())
        assert 'Redistribution' in (directory / 'LICENSE.BSD-3-Clause').read_text()
        assert (directory / 'LICENSE.EPL-2').is_file()
        assert (directory / 'NOTICE.md').is_file()
        for entry in library['files']:
            path = directory / entry['path']
            assert path.resolve().is_relative_to(directory.resolve())
            assert hashlib.sha256(path.read_bytes()).hexdigest() == entry['sha256'], str(path)
            count += 1
    tls = json.loads((component / 'TLS_UPSTREAM.json').read_text())
    assert len(tls['commit']) == 40 and len(tls['archive_sha256']) == 64
    assert tls['selected_license'] == 'Apache-2.0'
    directory = component / tls['directory']
    assert directory.resolve().is_relative_to(component.resolve())
    assert 'Apache License' in (directory / 'LICENSE').read_text()
    tls_count = 0
    for entry in tls['files']:
        path = directory / entry['path']
        assert path.resolve().is_relative_to(directory.resolve())
        assert hashlib.sha256(path.read_bytes()).hexdigest() == entry['sha256'], str(path)
        tls_count += 1
    for header in ('Lwm2m.h', 'lwm2m/Client.h', 'lwm2m/Transport.h', 'lwm2m/UdpTransport.h',
                   'lwm2m/Security.h', 'lwm2m/DtlsTransport.h', 'lwm2m/ProvisioningStore.h',
                   'lwm2m/FileProvisioningStore.h', 'lwm2m/NvsProvisioningStore.h'):
        assert (component / 'include' / header).is_file(), header
    assert 'MIT License' in (component / 'LICENSE.md').read_text()
    visited = set()
    links = 0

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
    print(f'LWM2M_PACKAGE_OK wakaama_files={count} tls_files={tls_count} links={links} documents={len(visited)}')


if __name__ == '__main__':
    main()
