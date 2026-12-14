# Link sniffer firmware (listen only). Build:
#   cmake -S . -B build -G Ninja -DPICO_SDK_PATH=/path/to/pico-sdk -DPICO_BOARD=pico2   (or pico)
#   cmake --build build      -> build/link_sniffer.uf2
cmake_minimum_required(VERSION 3.13)
include(pico_sdk_import.cmake)
project(link_sniffer C CXX ASM)
set(CMAKE_C_STANDARD 11)
pico_sdk_init()

add_executable(link_sniffer main.c)
pico_generate_pio_header(link_sniffer ${CMAKE_CURRENT_LIST_DIR}/sniff.pio)
target_link_libraries(link_sniffer pico_stdlib pico_multicore hardware_pio hardware_clocks)
target_compile_definitions(link_sniffer PRIVATE PICO_STDIO_ENABLE_CRLF_SUPPORT=0 PICO_STDIO_DEFAULT_CRLF=0
    PICO_STDIO_USB_TASK_INTERVAL_US=100)
pico_enable_stdio_usb(link_sniffer 1)
pico_enable_stdio_uart(link_sniffer 0)
pico_add_extra_outputs(link_sniffer)
