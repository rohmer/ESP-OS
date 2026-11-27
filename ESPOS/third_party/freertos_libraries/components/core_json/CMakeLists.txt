idf_component_register(SRCS "upstream/source/core_json.c"
                       INCLUDE_DIRS "upstream/source/include")
target_compile_features(${COMPONENT_LIB} PUBLIC c_std_99)
target_compile_definitions(${COMPONENT_LIB} PUBLIC ESPOS_USE_CORE_JSON=1)
