include("${CMAKE_CURRENT_LIST_DIR}/upstream/mqttFilePaths.cmake")
idf_component_register(SRCS ${MQTT_SOURCES} ${MQTT_SERIALIZER_SOURCES}
                       INCLUDE_DIRS "include" ${MQTT_INCLUDE_PUBLIC_DIRS})
target_compile_features(${COMPONENT_LIB} PUBLIC c_std_99)
target_compile_definitions(${COMPONENT_LIB} PUBLIC ESPOS_USE_CORE_MQTT=1)
