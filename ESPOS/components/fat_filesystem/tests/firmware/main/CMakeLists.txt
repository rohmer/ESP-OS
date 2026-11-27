idf_component_register(SRCS "main.cpp" INCLUDE_DIRS "."
    PRIV_REQUIRES fat_filesystem esp_system esp_timer heap)
target_compile_features(${COMPONENT_LIB} PRIVATE cxx_std_20)
