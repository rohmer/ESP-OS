include("${CMAKE_CURRENT_LIST_DIR}/upstream/coreSntpFilePaths.cmake")
idf_component_register(SRCS ${CORE_SNTP_SOURCES}
                       INCLUDE_DIRS "include" ${CORE_SNTP_INCLUDE_PUBLIC_DIRS})
target_compile_features(${COMPONENT_LIB} PUBLIC c_std_99)
target_compile_definitions(${COMPONENT_LIB} PUBLIC ESPOS_USE_CORE_SNTP=1)
