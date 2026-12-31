cmake_minimum_required(VERSION 3.13)

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)

# Raspberry Pi Pico VS Code extension integration.
if(WIN32)
    set(USERHOME $ENV{USERPROFILE})
else()
    set(USERHOME $ENV{HOME})
endif()
set(sdkVersion 2.3.1)
set(toolchainVersion 15_2_Rel1)
set(picotoolVersion 2.3.1)
set(picoVscode ${USERHOME}/.vscode/extensions/raspberry-pi.raspberry-pi-pico-0.23.0/scripts/pico-vscode.cmake)
if(EXISTS ${picoVscode})
    include(${picoVscode})
endif()

set(PICO_BOARD pico CACHE STRING "Board type")
set(APP_HARDWARE "waveshare_pico_lcd_1_14" CACHE STRING
    "Application display/input hardware")
set(APP_DISPLAY_SPI_BAUDRATE 10000000 CACHE STRING
    "Application LCD SPI clock in Hz")
option(APP_ENABLE_PLATFORMER "Include the platformer demo app" ON)
option(APP_ENABLE_SSH "Include the SSH app and service" ON)
# Preserve explicit opt-outs in existing build directories.
if(DEFINED APP_ENABLE_MINI_BOMBERS AND NOT DEFINED APP_ENABLE_PICO_BOMBERS)
    set(APP_ENABLE_PICO_BOMBERS "${APP_ENABLE_MINI_BOMBERS}" CACHE BOOL "Include the Pico Bombers game")
endif()
option(APP_ENABLE_PICO_BOMBERS "Include the Pico Bombers game" ON)
option(APP_COOP_SELFTEST "Enable two-board USB test commands on the lab bench" OFF)
set_property(CACHE APP_HARDWARE PROPERTY STRINGS
    waveshare_pico_lcd_1_14
    spotpear_rpi_lcd_1_54
    geeekpi_ep0172)

include(cmake/pico_sdk_import.cmake)

project(pico-lcd C CXX ASM)

pico_sdk_init()

if(APP_COOP_SELFTEST)
    if(NOT APP_ENABLE_PICO_BOMBERS OR NOT
       ((PICO_BOARD STREQUAL "pico2_w" AND APP_HARDWARE STREQUAL "geeekpi_ep0172") OR
        (PICO_BOARD STREQUAL "pico_w" AND APP_HARDWARE STREQUAL "waveshare_pico_lcd_1_14")))
        message(FATAL_ERROR "Co-op self-test requires a supported Wi-Fi test board")
    endif()
    add_compile_definitions(APP_COOP_SELFTEST=1)
endif()

add_compile_definitions(
    APP_DISPLAY_SPI_BAUDRATE=${APP_DISPLAY_SPI_BAUDRATE})
if(APP_ENABLE_PLATFORMER)
    add_compile_definitions(APP_ENABLE_PLATFORMER=1)
else()
    add_compile_definitions(APP_ENABLE_PLATFORMER=0)
endif()
if(APP_ENABLE_SSH)
    add_compile_definitions(APP_ENABLE_SSH=1)
else()
    add_compile_definitions(APP_ENABLE_SSH=0)
endif()
if(APP_ENABLE_PICO_BOMBERS)
    add_compile_definitions(APP_ENABLE_PICO_BOMBERS=1)
else()
    add_compile_definitions(APP_ENABLE_PICO_BOMBERS=0)
endif()
if(APP_HARDWARE STREQUAL "geeekpi_ep0172")
    add_compile_definitions(APP_INPUT_HOME_CLICK_B=1)
else()
    add_compile_definitions(APP_INPUT_HOME_CLICK_B=0)
endif()

set(smp_default OFF)
if(PICO_BOARD STREQUAL "pico2_w" AND APP_HARDWARE STREQUAL "geeekpi_ep0172")
    set(smp_default ON)
endif()
option(APP_ENABLE_SMP "Enable FreeRTOS SMP and the render worker on RP2350" ${smp_default})
if(APP_ENABLE_SMP)
    if(NOT PICO_PLATFORM MATCHES "^rp2350-arm")
        message(FATAL_ERROR "APP_ENABLE_SMP requires the RP2350 Arm FreeRTOS port")
    endif()
    # The kernel-linked SDK flash helper parks the other CPU during XIP writes.
    add_compile_definitions(APP_ENABLE_SMP=1)
else()
    add_compile_definitions(APP_ENABLE_SMP=0 PICO_FLASH_ASSUME_CORE1_SAFE=1)
endif()

set(FREERTOS_KERNEL_PATH
    ${CMAKE_CURRENT_LIST_DIR}/third_party/FreeRTOS-Kernel)
set(FREERTOS_CONFIG_FILE_DIRECTORY
    ${CMAKE_CURRENT_LIST_DIR}/firmware/apps)
if(PICO_PLATFORM MATCHES "^rp2350")
    set(APP_FREERTOS_PORT RP2350_ARM_NTZ)
else()
    set(APP_FREERTOS_PORT RP2040)
endif()
add_subdirectory(
    third_party/FreeRTOS-Kernel/portable/ThirdParty/GCC/${APP_FREERTOS_PORT}
    FreeRTOS-Kernel)

add_subdirectory(common)
add_subdirectory(third_party/waveshare/Config)
add_subdirectory(third_party/waveshare/Fonts)
add_subdirectory(third_party/waveshare/GUI)
add_subdirectory(third_party/waveshare/LCD)
if(PICO_CYW43_SUPPORTED AND APP_ENABLE_SSH)
    add_subdirectory(third_party/libssh2/pico)
endif()
add_subdirectory(platform)
add_subdirectory(firmware/apps/system)
add_subdirectory(ui)
add_subdirectory(apps/launcher)
add_subdirectory(apps/calculator)
add_subdirectory(apps/snake)
if(APP_ENABLE_PICO_BOMBERS)
    add_subdirectory(apps/pico_bombers)
endif()
if(APP_ENABLE_PLATFORMER)
    add_subdirectory(apps/platformer_demo)
endif()
add_subdirectory(apps/temperature)
add_subdirectory(apps/settings)
add_subdirectory(apps/weather)
if(APP_ENABLE_SSH)
    add_subdirectory(apps/ssh)
endif()
add_subdirectory(firmware/apps)
