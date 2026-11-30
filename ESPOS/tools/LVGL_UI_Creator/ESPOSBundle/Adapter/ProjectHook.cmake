# Run after upstream has declared its editor/code-generator targets. Deployment
# glue stays in ESPOS; the fetched repository is never modified.
function(espos_attach_editor_adapter)
    include("${CMAKE_CURRENT_FUNCTION_LIST_DIR}/Integrate.cmake")
endfunction()
cmake_language(DEFER CALL espos_attach_editor_adapter)
