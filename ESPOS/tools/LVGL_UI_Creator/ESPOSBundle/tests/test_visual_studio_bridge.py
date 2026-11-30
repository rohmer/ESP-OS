"""Run the actual MSBuild bridge with a disposable build/package entry point."""
from copy import deepcopy
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest
import xml.etree.ElementTree as ET


BUNDLE = Path(__file__).resolve().parents[1]
PROJECT = BUNDLE.parent / "UICreator/UICreator.vcxproj"
NAMESPACE = "http://schemas.microsoft.com/developer/msbuild/2003"
ET.register_namespace("", NAMESPACE)


def tag(name):
    return "{" + NAMESPACE + "}" + name


def msbuild_executable():
    selected = os.environ.get("MSBUILD_EXE_PATH") or shutil.which("MSBuild.exe")
    if selected and Path(selected).is_file():
        return selected
    for variable in ("ProgramFiles", "ProgramFiles(x86)"):
        base = Path(os.environ.get(variable, "C:/Program Files")) / "Microsoft Visual Studio"
        candidates = sorted(base.glob("*/*/MSBuild/Current/Bin/MSBuild.exe"), reverse=True)
        if candidates:
            return str(candidates[0])
    return None


class VisualStudioBridgeTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.msbuild = msbuild_executable()
        if os.name != "nt" or not cls.msbuild:
            raise unittest.SkipTest("Windows MSBuild is required for the Visual Studio bridge")

    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory(prefix="espos-vs-bridge-")
        self.addCleanup(self.temporary.cleanup)
        self.root = Path(self.temporary.name)
        self.bundle = self.root / "bundle with spaces"
        self.bundle.mkdir()
        shutil.copyfile(BUNDLE / "VisualStudio.targets", self.bundle / "VisualStudio.targets")
        (self.bundle / "upstream.json").write_text("{}\n", encoding="utf-8")
        self.result = self.root / "build-result.json"
        self.script = self.bundle / "Build.ps1"
        self.script.write_text(
            "param([string]$Configuration, [int]$Jobs, [string]$RuntimeDirectory)\n"
            "if ($env:ESPOS_BRIDGE_FAKE_FAIL -eq '1') { exit 7 }\n"
            "@{Configuration=$Configuration; Jobs=$Jobs; RuntimeDirectory=$RuntimeDirectory} | "
            "ConvertTo-Json | Set-Content -LiteralPath $env:ESPOS_BRIDGE_RESULT -Encoding UTF8\n",
            encoding="utf-8")
        self.project = self.root / "bridge.proj"
        document = ET.Element(tag("Project"), DefaultTargets="Build")
        properties = ET.SubElement(document, tag("PropertyGroup"))
        for name, value in (("Configuration", "Release"), ("Platform", "x64"),
                            ("BuildDependsOn", "LegacyCompile"), ("RebuildDependsOn", "LegacyCompile")):
            ET.SubElement(properties, tag(name)).text = value
        for name, dependency in (("Build", "$(BuildDependsOn)"), ("Rebuild", "$(RebuildDependsOn)")):
            ET.SubElement(document, tag("Target"), Name=name, DependsOnTargets=dependency)
        legacy = ET.SubElement(document, tag("Target"), Name="LegacyCompile")
        ET.SubElement(legacy, tag("WriteLinesToFile"), File=str(self.root / "legacy-compile.txt"), Lines="legacy")
        # Execute the real checked-in asset-hook conditions. Bodies write a
        # marker instead of copying files from a real developer's project.
        for original in ET.parse(PROJECT).getroot().findall(tag("Target")):
            if original.get("AfterTargets") != "Build":
                continue
            target = deepcopy(original)
            for child in list(target):
                target.remove(child)
            ET.SubElement(target, tag("WriteLinesToFile"),
                          File=str(self.root / (target.get("Name") + ".txt")), Lines="legacy asset hook")
            document.append(target)
        ET.SubElement(document, tag("Import"), Project=str(self.bundle / "VisualStudio.targets"))
        ET.ElementTree(document).write(self.project, encoding="utf-8", xml_declaration=True)

    def invoke(self, target="Build", properties=None, project=None):
        environment = os.environ.copy()
        environment["ESPOS_BRIDGE_RESULT"] = str(self.result)
        arguments = [self.msbuild, str(project or self.project), "/nologo", "/v:minimal", "/m:1", "/t:" + target]
        for name, value in (properties or {}).items():
            arguments.append("/p:" + name + "=" + value)
        return subprocess.run(arguments, env=environment, capture_output=True, text=True, timeout=45)

    def assert_success(self, completed):
        self.assertEqual(completed.returncode, 0, completed.stdout + completed.stderr)

    def assert_no_legacy_outputs(self):
        self.assertFalse((self.root / "legacy-compile.txt").exists())
        self.assertFalse(list(self.root.glob("Bundle*.txt")))
        self.assertFalse((self.root / "CopyNativeRuntimeLibraries.txt").exists())

    def test_build_delegates_and_disables_legacy_asset_hooks(self):
        self.assert_success(self.invoke())
        result = json.loads(self.result.read_text(encoding="utf-8-sig"))
        self.assertEqual(result["Configuration"], "Release")
        self.assertEqual(result["Jobs"], 4)
        self.assertEqual(Path(result["RuntimeDirectory"]), self.bundle / "runtime/windows-x64")
        self.assert_no_legacy_outputs()

    def test_rebuild_forwards_configuration_and_jobs(self):
        self.assert_success(self.invoke("Rebuild", {"Configuration": "Debug", "ESPOSUIDesignerJobs": "6"}))
        result = json.loads(self.result.read_text(encoding="utf-8-sig"))
        self.assertEqual(result["Configuration"], "Debug")
        self.assertEqual(result["Jobs"], 6)
        self.assert_no_legacy_outputs()

    def test_win32_rejected_before_build_script_runs(self):
        completed = self.invoke(properties={"Platform": "Win32"})
        self.assertNotEqual(completed.returncode, 0)
        self.assertIn("requires x64", completed.stdout + completed.stderr)
        self.assertFalse(self.result.exists())
        self.assert_no_legacy_outputs()

    def test_failed_build_propagates_without_legacy_fallback(self):
        previous = os.environ.get("ESPOS_BRIDGE_FAKE_FAIL")
        os.environ["ESPOS_BRIDGE_FAKE_FAIL"] = "1"
        try:
            completed = self.invoke()
        finally:
            if previous is None:
                os.environ.pop("ESPOS_BRIDGE_FAKE_FAIL", None)
            else:
                os.environ["ESPOS_BRIDGE_FAKE_FAIL"] = previous
        self.assertNotEqual(completed.returncode, 0)
        self.assertFalse(self.result.exists())
        self.assert_no_legacy_outputs()

    def test_explicit_legacy_opt_out_keeps_original_build(self):
        self.assert_success(self.invoke(properties={"ESPOSUseGitHubUIDesigner": "false"}))
        self.assertFalse(self.result.exists())
        self.assertTrue((self.root / "legacy-compile.txt").is_file())
        self.assertTrue((self.root / "BundleLanguageModels.txt").is_file())

    def test_design_time_build_does_not_fetch_or_compile(self):
        self.assert_success(self.invoke(properties={"DesignTimeBuild": "true"}))
        self.assertFalse(self.result.exists())
        self.assert_no_legacy_outputs()

    def test_real_vcxproj_routes_without_compiling_copied_sources(self):
        self.assert_success(self.invoke(properties={
            "Configuration": "Release", "Platform": "x64",
            "ESPOSUIDesignerBuildScript": str(self.script),
            "ESPOSUIDesignerRuntimeDirectory": str(self.root / "packaged runtime"),
        }, project=PROJECT))
        result = json.loads(self.result.read_text(encoding="utf-8-sig"))
        self.assertEqual(Path(result["RuntimeDirectory"]), self.root / "packaged runtime")


if __name__ == "__main__":
    unittest.main()
