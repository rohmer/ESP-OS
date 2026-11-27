idf_component_register(SRCS main.cpp INCLUDE_DIRS "." REQUIRES coap esp_timer)
target_compile_features(${COMPONENT_LIB} PUBLIC cxx_std_20)
