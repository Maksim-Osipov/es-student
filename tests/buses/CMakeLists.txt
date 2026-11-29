set(BUS_PROJECT ${ROOT}/411-i2c-spi)
add_executable(bus_runtime model.c
    ${BUS_PROJECT}/platform/platform.c
    ${BUS_PROJECT}/logic/slave/slave.c
    ${BUS_PROJECT}/logic/api/api.c ${BUS_PROJECT}/logic/api/api-callbacks.c
    ${ROOT}/libs/stdio-text-protocol/src/stdio-text-protocol.c)
target_include_directories(bus_runtime PRIVATE sdk ${BUS_PROJECT} ${BUS_PROJECT}/logic
    ${ROOT}/libs/stdio-text-protocol/include)
if(MSVC)
    target_compile_options(bus_runtime PRIVATE /W4 /UNDEBUG /experimental:c11atomics)
    target_compile_definitions(bus_runtime PRIVATE _CRT_SECURE_NO_WARNINGS)
else()
    target_compile_options(bus_runtime PRIVATE -Wall -Wextra -Werror -UNDEBUG)
endif()
add_test(NAME i2c_spi_exchange COMMAND ${Python3_EXECUTABLE}
    ${ROOT}/tools/generate-bus-examples.py --runtime $<TARGET_FILE:bus_runtime>)
