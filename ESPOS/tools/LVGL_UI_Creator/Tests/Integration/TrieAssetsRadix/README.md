# Exported UI radix model compatibility

This fixture tests the deployment combination of the exported Creator
serialization/runtime and the pinned AdvancedKeyboard prediction engine.
It compiles the production `ProjectTries.cpp` and shared prediction sources,
then links the matching Windows Release UI archives. The ordinary legacy
Creator tests continue using their own bundled prediction version.

From a matching Visual Studio x64 developer environment:

```powershell
cmake -S ESPOS/tools/LVGL_UI_Creator/Tests/Integration/TrieAssetsRadix -B build/ui-radix-assets -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/ui-radix-assets
ctest --test-dir build/ui-radix-assets --output-on-failure
```

Override `CREATOR_RUNTIME_BUILD` and `ADVANCED_KEYBOARD_ROOT` when needed.
`UICreatorRadixAssetTests.exe <authored-project.json> [authored-project.pb]`
additionally validates the supplied project's model catalog and optionally
loads its complete Protobuf UI without changing either file.

Coverage includes v3 compatibility, a compressed v4 model, NGIX v2 creation,
binary wire round trips, borrowed/owned storage lifetimes and prediction after
input release. Negative cases reject every truncation, unsupported versions,
forged logical counts, NUL labels, wrong index version, forged checkpoints and
incorrect subtree mass through the shared full structural validator.
