# ESP-OS memory management

Use the built-in **grasp** component for new or changed ESP-OS firmware C++
dynamic-memory ownership. This records the user's project-wide preference.
See `components/grasp/README.md` and `docs/memory-management.md` for examples.

- Prefer static storage for bounded, permanent services such as the boot cron
  scheduler. Do not introduce heap allocation merely to use grasp.
- Use `grasp::Buffer`, `grasp::makeUnique`, `grasp::Allocator`/container aliases,
  or explicit `grasp::allocate` and `grasp::free`. Check fallible results.
- Select placement explicitly: internal RAM for control/ISR/cache-disabled
  paths, `PreferExternal` for bulk data with fallback, `RequireExternal` when
  internal fallback is unacceptable. Preserve hardware alignment and capability
  requirements. Never silently remove DMA or executable requirements.
- Keep allocation and deallocation paired through grasp. Do not override global
  `new`/`delete` or libc allocation. Driver-owned handles must use their SDK release
  functions; mapped flash remains mapped rather than copied to RAM.
- Vendored dependencies, ESP-IDF/FreeRTOS internals and managed C# desktop tools
  keep their own allocation contracts. Do not mechanically rewrite them.
- Add `grasp` to an IDF component's `REQUIRES` (public header use) or
  `PRIV_REQUIRES` (implementation use). Public APIs require C++20.
