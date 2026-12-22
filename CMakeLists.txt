cmake_minimum_required(VERSION 3.13)
set(PICO_BOARD pico2_w CACHE STRING "")
include($ENV{PICO_SDK_PATH}/external/pico_sdk_import.cmake)
project(ytplay C CXX ASM)
pico_sdk_init()
# picoos is at the start of flash, so the player goes after its files; the browser is at 0x10398000
file(WRITE ${CMAKE_BINARY_DIR}/pico_flash_region.ld "FLASH(rx) : ORIGIN = 0x10310000, LENGTH = 544k\n")
file(GLOB DEC ${CMAKE_CURRENT_LIST_DIR}/dec/*.c)
if(BENCH) # speed test: a clip in the program instead of Wi-Fi
  set(FEED bench.c)
else()
  set(FEED stream.c)
endif()
add_executable(ytplay play.c ${FEED} lcd.c ithread_stub.c ${DEC})
target_include_directories(ytplay PRIVATE ${CMAKE_CURRENT_LIST_DIR}/dec ${CMAKE_CURRENT_LIST_DIR} ${PICO_LWIP_PATH}/src/apps/altcp_tls)
target_compile_options(ytplay PRIVATE -O3 -w)
# the slot is nearly full: TLS setup, certificates and stream.c built small (ciphers and pjpeg.h stay fast)
file(GLOB SMALL $ENV{PICO_MBEDTLS_PATH}/library/x509*.c $ENV{PICO_MBEDTLS_PATH}/library/ssl_*.c
    $ENV{PICO_MBEDTLS_PATH}/library/pk*.c $ENV{PICO_MBEDTLS_PATH}/library/asn1*.c $ENV{PICO_MBEDTLS_PATH}/library/rsa*.c
    $ENV{PICO_MBEDTLS_PATH}/library/oid.c ${CMAKE_CURRENT_LIST_DIR}/stream.c)
set_source_files_properties(${SMALL} PROPERTIES COMPILE_OPTIONS -Os)
target_compile_definitions(ytplay PRIVATE CYW43_CHIPSET_FIRMWARE_INCLUDE_FILE="wifi_fw.h" PICO_BUILD ARMV8 DISABLE_MULTI PICO_HEAP_SIZE=0x800 PICO_MALLOC_PANIC=0 PICO_FLASH_SPI_CLKDIV=2 PICO_EMBED_XIP_SETUP=1)
target_link_libraries(ytplay pico_stdlib pico_multicore hardware_clocks hardware_spi hardware_dma hardware_flash hardware_watchdog
    pico_cyw43_arch_lwip_poll pico_lwip_mbedtls pico_mbedtls)
if(BENCH)
  target_compile_definitions(ytplay PRIVATE BENCH="${BENCH}")
endif()
target_link_options(ytplay PRIVATE -Wl,--undefined=app_label) # picoapp.h
pico_enable_stdio_usb(ytplay 1)
pico_enable_stdio_uart(ytplay 0)
pico_add_extra_outputs(ytplay)
