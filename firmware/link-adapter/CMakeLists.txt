# LibreIR link adapter firmware. Build:
#   cmake -S . -B build -G Ninja -DPICO_SDK_PATH=/path/to/pico-sdk -DPICO_BOARD=pico2   (or pico)
#   cmake --build build      -> build/libreir_link.uf2
# Options: -DLINK_BITRATE=20000000, -DPIN_LINK_OUT=... (see main.c)
cmake_minimum_required(VERSION 3.13)
include(pico_sdk_import.cmake)
project(libreir_link C CXX ASM)
set(CMAKE_C_STANDARD 11)
pico_sdk_init()

add_executable(libreir_link main.c)
pico_generate_pio_header(libreir_link ${CMAKE_CURRENT_LIST_DIR}/link.pio)
target_link_libraries(libreir_link pico_stdlib hardware_pio hardware_clocks)
target_compile_definitions(libreir_link PRIVATE PICO_STDIO_ENABLE_CRLF_SUPPORT=0 PICO_STDIO_DEFAULT_CRLF=0
    PICO_STDIO_USB_TASK_INTERVAL_US=100)
foreach(opt LINK_BITRATE PIN_LINK_OUT PIN_LINK_IN PIN_RESET PIN_ANALYSE PIN_ERROR RESET_ACTIVE_LOW ERROR_ACTIVE_LOW)
    if(DEFINED ${opt})
        target_compile_definitions(libreir_link PRIVATE ${opt}=${${opt}})
    endif()
endforeach()
pico_enable_stdio_usb(libreir_link 1)
pico_enable_stdio_uart(libreir_link 0)
pico_add_extra_outputs(libreir_link)
