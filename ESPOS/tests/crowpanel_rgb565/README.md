# CrowPanel RGB565 regression

This test compiles the pinned LovyanGFX drawing sources without modifying them.
It calls the real typed `LGFX_Device::pushImage(..., rgb565_t*)`, `create_pc`,
pixel-copy conversion and `Panel_FrameBufferBase` writes. A small panel fixture
supplies framebuffer storage and the destination color depth. Host stubs supply
GPIO/time services, and the SDL header sentinel selects LovyanGFX's ordinary
host heap functions without opening a window. Unused optional CJK font blobs
have host-only placeholder definitions; this suite never renders those fonts.

Run in an x64 Visual Studio developer environment. Windows needs clang-cl to
compile the unchanged vendor's GNU packed attributes:

```powershell
$clang = 'C:/Program Files/Microsoft Visual Studio/18/Community/VC/Tools/Llvm/x64/bin/clang-cl.exe'
cmake -S ESPOS/tests/crowpanel_rgb565 -B build/crowpanel-rgb565-clang -G Ninja -DCMAKE_BUILD_TYPE=Release "-DCMAKE_C_COMPILER=$clang" "-DCMAKE_CXX_COMPILER=$clang"
cmake --build build/crowpanel-rgb565-clang
ctest --test-dir build/crowpanel-rgb565-clang --output-on-failure -V
```

The vendor's serial-style `rgb565_2Byte` destination changes native red `F800`
to framebuffer word `00F8`, and the boot navy `08A4` to `A408`. The native SDK
RGB destination `rgb565_nonswapped` preserves both words. The suite checks twelve
colors, native byte order, both `setSwapBytes` values, padded source rows, source
immutability, framebuffer guard regions, and generic `fillRect` red/navy output.
The typed source overload deliberately ignores `setSwapBytes`; the destination
format must agree with the SDK framebuffer contract.

This is a host conversion/drawing regression. GPIO wiring, RGB scanout timing,
cache synchronization and physical display appearance require the actual board.
