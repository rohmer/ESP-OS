idf_component_register(SRCS Compile.cpp INCLUDE_DIRS .
    REQUIRES mdns_service http_service mqtt_outbox)
target_compile_features(${COMPONENT_LIB} PUBLIC cxx_std_20)
