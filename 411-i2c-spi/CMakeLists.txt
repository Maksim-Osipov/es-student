cmake_minimum_required(VERSION 3.15)
set(PICO_BOARD pico)
set(PICO_PLATFORM rp2040)
include(pico_sdk_import.cmake)

project(411_i2c_spi)
pico_sdk_init()
option(LESSON_413_BLINK "Build the intermediate core 1 blink demo" OFF)

add_compile_options(-Wall -Wextra)
add_subdirectory(../libs ${CMAKE_BINARY_DIR}/libs)

add_library(platform STATIC platform/platform.c)
target_include_directories(platform PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(platform PRIVATE pico_stdlib hardware_i2c hardware_spi
    pico_i2c_slave pico_multicore)

add_library(logic STATIC
    logic/api/api.c
    logic/api/api-callbacks.c
    logic/slave/slave.c)
target_include_directories(logic PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/logic)
target_link_libraries(logic PUBLIC stdio_text_protocol PRIVATE platform)
if(LESSON_413_BLINK)
    target_compile_definitions(logic PRIVATE LESSON_413_BLINK=1)
endif()

add_executable(${PROJECT_NAME} main.c)
target_link_libraries(${PROJECT_NAME} PRIVATE logic platform pico_stdlib)
if(LESSON_413_BLINK)
    set_target_properties(${PROJECT_NAME} PROPERTIES OUTPUT_NAME 411_core1_blink)
endif()
pico_enable_stdio_usb(${PROJECT_NAME} 1)
pico_enable_stdio_uart(${PROJECT_NAME} 0)
pico_add_extra_outputs(${PROJECT_NAME})
