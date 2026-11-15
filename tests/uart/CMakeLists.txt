set(UART_PROJECT ${ROOT}/331-uart)
set(UART_COMMON model.c ${UART_PROJECT}/platform/platform.c
    ${UART_PROJECT}/logic/edge-task/edge-task.c ${UART_PROJECT}/logic/uart-task/uart-task.c
    ${UART_PROJECT}/logic/block-task/block-task.c ${ROOT}/libs/systime/src/systime.c)
add_executable(test_uart test_uart.c ${UART_COMMON})
add_executable(uart_runtime runtime.c ${UART_COMMON}
    ${UART_PROJECT}/logic/api/api.c ${UART_PROJECT}/logic/api/api-callbacks.c
    ${UART_PROJECT}/logic/led-task/led-task.c ${UART_PROJECT}/logic/button-task/button-task.c
    ${UART_PROJECT}/logic/pi-task/pi-task.c ${ROOT}/libs/stdio-text-protocol/src/stdio-text-protocol.c
    ${ROOT}/libs/profiling/src/profiling.c)
foreach(target test_uart uart_runtime)
    target_include_directories(${target} PRIVATE . sdk ${CMAKE_CURRENT_SOURCE_DIR}/../recorder/sdk
        ${UART_PROJECT} ${UART_PROJECT}/logic
        ${ROOT}/libs/systime/include ${ROOT}/libs/profiling/include
        ${ROOT}/libs/device/include ${ROOT}/libs/stdio-text-protocol/include)
    target_compile_definitions(${target} PRIVATE PROFILING_STOPWATCH_COUNT=8)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /UNDEBUG)
        target_compile_definitions(${target} PRIVATE _CRT_SECURE_NO_WARNINGS)
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Werror -UNDEBUG)
        target_link_libraries(${target} PRIVATE m)
    endif()
endforeach()
if(MSVC)
    target_compile_options(uart_runtime PRIVATE /FI${CMAKE_CURRENT_SOURCE_DIR}/../host/capture.h)
else()
    target_compile_options(uart_runtime PRIVATE -include ${CMAKE_CURRENT_SOURCE_DIR}/../host/capture.h)
endif()
add_test(NAME uart_peripherals COMMAND test_uart)
add_test(NAME uart_api COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/test_api.py $<TARGET_FILE:uart_runtime>)
