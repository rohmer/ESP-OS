idf_component_register(SRCS "main.cpp" REQUIRES Drivers esp_timer)
target_compile_features(${COMPONENT_LIB} PRIVATE cxx_std_17)
option(PERIPHERALS_RUN_ANALOG_HARDWARE "Open the physical ADC/DAC during this smoke test" OFF)
option(PERIPHERALS_QEMU_TIMER_ONLY "Avoid linking SDK analog calibration into the emulator image" OFF)
target_compile_definitions(${COMPONENT_LIB} PRIVATE
    PERIPHERALS_RUN_ANALOG_HARDWARE=$<BOOL:${PERIPHERALS_RUN_ANALOG_HARDWARE}>
    PERIPHERALS_QEMU_TIMER_ONLY=$<BOOL:${PERIPHERALS_QEMU_TIMER_ONLY}>)
