set(RECORDER ${ROOT}/321-audio-recorder)
set(RECORDER_COMMON model.c ${RECORDER}/platform/platform.c
    ${RECORDER}/logic/block-task/block-task.c ${RECORDER}/logic/stream-task/stream-task.c
    ${ROOT}/libs/systime/src/systime.c)
add_executable(test_recorder test_recorder.c ${RECORDER_COMMON})
add_executable(recorder_runtime runtime.c ${RECORDER_COMMON}
    ${RECORDER}/logic/api/api.c ${RECORDER}/logic/api/api-callbacks.c
    ${RECORDER}/logic/led-task/led-task.c ${RECORDER}/logic/button-task/button-task.c
    ${RECORDER}/logic/pi-task/pi-task.c ${RECORDER}/logic/telemetry-task/telemetry-task.c
    ${ROOT}/libs/stdio-text-protocol/src/stdio-text-protocol.c
    ${ROOT}/libs/profiling/src/profiling.c)
foreach(target test_recorder recorder_runtime)
    target_include_directories(${target} PRIVATE . sdk ${RECORDER} ${RECORDER}/logic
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
    target_compile_options(recorder_runtime PRIVATE /FI${CMAKE_CURRENT_SOURCE_DIR}/../host/capture.h)
else()
    target_compile_options(recorder_runtime PRIVATE -include ${CMAKE_CURRENT_SOURCE_DIR}/../host/capture.h)
endif()
add_test(NAME recorder_peripherals COMMAND test_recorder)
add_test(NAME recorder_api_and_receiver COMMAND ${Python3_EXECUTABLE}
    ${CMAKE_CURRENT_SOURCE_DIR}/test_receiver.py $<TARGET_FILE:recorder_runtime>)
