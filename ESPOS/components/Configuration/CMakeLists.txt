idf_build_get_property(espos_build_dir BUILD_DIR)
idf_component_register(
    SRCS "ConfiguredDrivers.cpp" "${espos_build_dir}/generated/espos_config.cpp"
    INCLUDE_DIRS "."
    REQUIRES Drivers)
