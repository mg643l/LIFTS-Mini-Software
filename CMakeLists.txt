# Generated Cmake Pico project file

cmake_minimum_required(VERSION 3.13)

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Initialise pico_sdk from installed location
# (note this can come from environment, CMake cache etc)

# == DO NOT EDIT THE FOLLOWING LINES for the Raspberry Pi Pico VS Code Extension to work ==
if(WIN32)
    set(USERHOME $ENV{USERPROFILE})
else()
    set(USERHOME $ENV{HOME})
endif()
set(sdkVersion 2.3.1)
set(toolchainVersion 15_2_Rel1)
set(picotoolVersion 2.3.1)
set(picoVscode ${USERHOME}/.pico-sdk/cmake/pico-vscode.cmake)
if (EXISTS ${picoVscode})
    include(${picoVscode})
endif()
# ====================================================================================
set(PICO_BOARD pico2 CACHE STRING "Board type")

# Pull in Raspberry Pi Pico SDK (must be before project)
include(pico_sdk_import.cmake)

project(LIFTS-Mini-Software C CXX ASM)

# Initialise the Raspberry Pi Pico SDK
pico_sdk_init()

# Add executable. Default name is the project name, version 0.1

add_executable(LIFTS-Mini-Software
        LIFTS-Mini-Software.c
        lib/board/board.c
        lib/board/spi_bus.c
        lib/logging/data_logger.c
        lib/status/status.c
        lib/storage/format_flash.c
        lib/storage/w25q128.c
        lib/bmp585/BMP585Sensor.c
        lib/lis3mdl/LIS3MDLSensor.c
        lib/lsm6dso32/LSM6DSO32Sensor.c
        lib/storage/flash_diskio.c
        lib/fatfs/ff.c
        lib/fatfs/ffunicode.c
        lib/usb/usb.c
        lib/usb/usb_descriptors.c
)

pico_set_program_name(LIFTS-Mini-Software "LIFTS-Mini-Software")
pico_set_program_version(LIFTS-Mini-Software "0.1")

# Modify the below lines to enable/disable output over UART/USB
pico_enable_stdio_uart(LIFTS-Mini-Software 0)
pico_enable_stdio_usb(LIFTS-Mini-Software 0)

# Add the standard library to the build
target_link_libraries(LIFTS-Mini-Software
        pico_stdlib)
target_link_libraries(LIFTS-Mini-Software
        tinyusb_device
        hardware_spi
        pico_multicore)
target_link_libraries(LIFTS-Mini-Software
        pico_rand)

# Add the standard include files to the build
target_include_directories(LIFTS-Mini-Software PRIVATE
        ${CMAKE_CURRENT_LIST_DIR}
        ${CMAKE_CURRENT_LIST_DIR}/lib
        ${CMAKE_CURRENT_LIST_DIR}/lib/fatfs
        ${CMAKE_CURRENT_LIST_DIR}/lib/usb
)

pico_add_extra_outputs(LIFTS-Mini-Software)

