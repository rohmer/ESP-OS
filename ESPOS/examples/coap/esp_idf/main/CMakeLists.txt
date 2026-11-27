idf_component_register(SRCS main.cpp INCLUDE_DIRS "."
    PRIV_REQUIRES coap nvs_flash esp_event esp_netif protocol_examples_common)
target_compile_features(${COMPONENT_LIB} PRIVATE cxx_std_20)
