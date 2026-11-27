include("${CMAKE_CURRENT_LIST_DIR}/upstream/mqttAgentFilePaths.cmake")
idf_component_register(SRCS ${MQTT_AGENT_SOURCES} "port/espos_mqtt_agent.c"
                       INCLUDE_DIRS "include" ${MQTT_AGENT_INCLUDE_PUBLIC_DIRS}
                       REQUIRES core_mqtt freertos)
target_compile_features(${COMPONENT_LIB} PUBLIC c_std_99)
target_compile_definitions(${COMPONENT_LIB} PUBLIC ESPOS_USE_CORE_MQTT_AGENT=1)
