idf_component_register(SRCS "main.cpp"
    "../../../../examples/runtime_settings/Settings.cpp"
    "../../../../examples/diagnostics/Sample.cpp"
    "../../../../examples/ota_manager/Update.cpp"
    REQUIRES runtime_settings diagnostics ota_manager app_state lvgl grasp)
target_compile_features(${COMPONENT_LIB} PUBLIC cxx_std_20)
