"""Embedded compatibility text is exact and uses portable-sized C++ literals."""
import importlib.util
import json
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT=Path(__file__).resolve().parents[3]/'CodeGeneration/Targets'
SPEC=importlib.util.spec_from_file_location('compat_embedding',ROOT/'GenerateCompat.py')
MODULE=importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(MODULE)


class CompatEmbeddingTests(unittest.TestCase):
    def assert_literal(self,source):
        encoded=MODULE.literal(source)
        chunks=re.findall(r'R"COMPAT\((.*?)\)COMPAT"',encoded,re.DOTALL)
        self.assertEqual(''.join(chunks),source)
        self.assertTrue(all(len(chunk.encode('utf-8'))<=16000 for chunk in chunks))

    def test_real_headers_are_preserved(self):
        for version in ('8','9'):
            with self.subTest(version=version):
                self.assert_literal((ROOT/('Compat'+version+'.h')).read_text(encoding='utf-8'))

    def test_unicode_line_boundaries_and_raw_characters(self):
        self.assert_literal(('😀"\\\n'+'x'*3998)*4)
        self.assertEqual(MODULE.literal(''),'""')

    def test_delimiter_collision_fails(self):
        with self.assertRaises(ValueError):
            MODULE.literal('unsafe )COMPAT" source')

    def test_checked_in_visual_studio_fallback_is_current(self):
        self.assertEqual((ROOT/'CompatSource.h').read_text(encoding='utf-8'),MODULE.generate(ROOT))

    def test_capabilities_literals_and_runtime_adapter_regeneration(self):
        header=(ROOT/'Capabilities.h').read_text(encoding='utf-8')
        chunks=re.findall(r'R"(\w*)\((.*?)\)\1"',header,re.DOTALL)
        self.assertTrue(all(len(part.encode('utf-8'))<=16000 for _,part in chunks))
        table=json.loads(''.join(part for _,part in chunks))
        self.assertEqual(set(table),{'9.5','9.3','9.2','9.1','8.3'})
        # Run the actual development generator in isolation. Its capability
        # reader must accept chunking and produce byte-identical runtime glue.
        with tempfile.TemporaryDirectory() as directory:
            isolated=Path(directory)
            targets=isolated/'CodeGeneration/Targets'
            targets.mkdir(parents=True)
            for name in ('Capabilities.h','Compat8.h','Compat9.h'):
                shutil.copy2(ROOT/name,targets/name)
            runtime=ROOT.parents[1]/'Runtime/compat'
            destination=isolated/'Runtime/compat'
            destination.mkdir(parents=True)
            shutil.copy2(runtime/'Generate.py',destination/'Generate.py')
            subprocess.run([sys.executable,str(destination/'Generate.py')],check=True)
            for name in ('Compat8.h','Compat9.h'):
                self.assertEqual((destination/name).read_text(encoding='utf-8'),
                                 (runtime/name).read_text(encoding='utf-8'))


if __name__=='__main__':
    unittest.main()
