# Generated Cmake Pico project file

cmake_minimum_required(VERSION 3.13)

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Initialise pico_sdk from installed location
# (note this can come from environment, CMake cache etc)

# == DO NEVER EDIT THE NEXT LINES for Raspberry Pi Pico VS Code Extension to work ==
if(WIN32)
    set(USERHOME $ENV{USERPROFILE})
else()
    set(USERHOME $ENV{HOME})
endif()
set(sdkVersion 2.0.0)
set(toolchainVersion 13_2_Rel1)
set(picotoolVersion 2.0.0)
include(LogicAnalyzer_Build_Settings.cmake)
include(${USERHOME}/.pico-sdk/cmake/pico-vscode.cmake)


# ====================================================================================
# Single supported target: Raspberry Pi Pico 2 (RP2350), non-turbo.
if(NOT BOARD_TYPE STREQUAL "BOARD_PICO_2")
    message(FATAL_ERROR "This firmware only builds for BOARD_PICO_2 (Raspberry Pi Pico 2 / RP2350).")
endif()

message(STATUS "Setting PICO_BOARD to pico2")
set(PICO_BOARD pico2 CACHE STRING "Board type")

if(NOT DEBUG_BUILD)
    message(STATUS "Forcing Release for RAM-only build")
    set(CMAKE_BUILD_TYPE Release)
endif()


# Pull in Raspberry Pi Pico SDK (must be before project)
include(pico_sdk_import.cmake)

project(LogicAnalyzer C CXX ASM)

# Initialise the Raspberry Pi Pico SDK
pico_sdk_init()

FILE(GLOB CSources *.c)
ADD_EXECUTABLE(LogicAnalyzer ${CSources})

# RAM-only build for the Pico 2 to improve timing precision.
if(NOT DEBUG_BUILD)
    message(STATUS "Setting RAM-only compilation")
    pico_set_binary_type(LogicAnalyzer copy_to_ram)
endif()

# Create C header file with the name <pio program>.pio.h
pico_generate_pio_header(${PROJECT_NAME}
        ${CMAKE_CURRENT_LIST_DIR}/LogicAnalyzer.pio
)

pico_set_program_name(LogicAnalyzer "LogicAnalyzer")
pico_set_program_version(LogicAnalyzer "6.0")
add_compile_definitions(FIRMWARE_VERSION="V6_0")

pico_enable_stdio_uart(LogicAnalyzer 0)
pico_enable_stdio_usb(LogicAnalyzer 1)

message(STATUS "Configuring for Pico 2")
add_compile_definitions(BUILD_PICO_2)

target_link_libraries(LogicAnalyzer
        pico_stdlib
        hardware_dma
        hardware_pio
        hardware_clocks
        hardware_flash
        hardware_adc
        hardware_exception
        hardware_vreg
        pico_multicore
        pico_base_headers
        cmsis_core
        )

pico_add_extra_outputs(LogicAnalyzer)

target_include_directories(LogicAnalyzer PRIVATE ${CMAKE_CURRENT_LIST_DIR} )

target_compile_definitions(LogicAnalyzer PUBLIC USBD_MANUFACTURER="Dr. Gusman" USBD_PRODUCT="LogicAnalyzer" USBD_VID=0x1209 USBD_PID=0x3020)
