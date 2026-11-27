find_program(keyboard_python NAMES python3 python REQUIRED)
execute_process(COMMAND "${keyboard_python}" "${SOURCE_DIR}/Targets/GenerateCompat.py"
    --output "${OUTPUT_DIR}/Targets/CompatSource.h"
    COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${keyboard_python}" "${SOURCE_DIR}/EmbedAdvancedKeyboard.py"
    "${SOURCE_DIR}/../LVSerial/Widgets/AdvancedKeyboard" "${OUTPUT_DIR}/AdvancedKeyboardSource.h"
    RESULT_VARIABLE keyboard_result)
if(NOT keyboard_result EQUAL 0)
    message(FATAL_ERROR "Cannot embed Advanced Keyboard export sources")
endif()
execute_process(COMMAND "${keyboard_python}" "${SOURCE_DIR}/EmbedMicroPython.py"
    "${SOURCE_DIR}/MicroPython" "${OUTPUT_DIR}/MicroPythonSource.h"
    RESULT_VARIABLE micropython_result)
if(NOT micropython_result EQUAL 0)
    message(FATAL_ERROR "Cannot embed MicroPython export runtime")
endif()
