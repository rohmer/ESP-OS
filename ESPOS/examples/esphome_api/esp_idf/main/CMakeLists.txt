idf_component_register(SRCS main.cpp INCLUDE_DIRS "."
    REQUIRES esphome_api esp_netif esp_event nvs_flash esp_hw_support esp_timer protocol_examples_common)
target_compile_features(${COMPONENT_LIB} PUBLIC cxx_std_20)
