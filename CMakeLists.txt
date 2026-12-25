cmake_minimum_required(VERSION 3.13)
set(PICO_BOARD pico2_w CACHE STRING "")
include($ENV{PICO_SDK_PATH}/external/pico_sdk_import.cmake)
project(ytplay C CXX ASM)
pico_sdk_init()
# picoos is at the start of flash, so the player goes after its files; the browser is at 0x103A8000
file(WRITE ${CMAKE_BINARY_DIR}/pico_flash_region.ld "FLASH(rx) : ORIGIN = 0x10310000, LENGTH = 608k\n")
file(GLOB DEC ${CMAKE_CURRENT_LIST_DIR}/dec/*.c)
if(BENCH) # speed test: a clip in the program instead of Wi-Fi
  set(FEED bench.c)
else()
  set(FEED stream.c)
endif()
set(OS ${CMAKE_CURRENT_LIST_DIR}/../os CACHE PATH "the picoos repo") # the Bluetooth keyboard is its code
set(BT ${OS}/src/bt_pico.c ${OS}/src/hidkeys.c ${OS}/src/keys.c)
# the headphones are picoos's code too: its sound.h, and these files with the SBC encoder they need
set(SOUND ${OS}/src/sound.c ${OS}/src/sound_pico.c CACHE STRING "what implements sound.h")
# Mbed TLS 4.1: picoos's list of its parts, and two more to read our certificates (root_ca.h, as text)
set(MBED $ENV{PICO_MBEDTLS_PATH})
file(STRINGS ${OS}/pico/mbedtls.txt TLS REGEX "^[a-z].*[.]c$")
file(STRINGS ${OS}/pico/mbedtls.txt TLS_DIRS REGEX "^[a-z].*/$")
list(APPEND TLS tf-psa-crypto/utilities/base64.c tf-psa-crypto/utilities/pem.c)
list(TRANSFORM TLS PREPEND ${MBED}/)
list(TRANSFORM TLS_DIRS PREPEND ${MBED}/)
# the SDK 2.2.0 knows only mbedTLS 3, so its pico_mbedtls is not used; tls41 makes its lwIP part fit
list(APPEND TLS $ENV{PICO_SDK_PATH}/src/rp2_common/pico_lwip/altcp_tls_mbedtls.c ${PICO_LWIP_PATH}/src/apps/altcp_tls/altcp_tls_mbedtls_mem.c)
add_executable(ytplay play.c ${FEED} lcd.c ithread_stub.c ${DEC} ${BT} ${SOUND} ${TLS})
target_include_directories(ytplay PRIVATE ${CMAKE_CURRENT_LIST_DIR}/tls41 ${TLS_DIRS})
target_compile_definitions(ytplay PRIVATE MBEDTLS_CONFIG_FILE="player_mbedtls.h" TF_PSA_CRYPTO_CONFIG_FILE="player_mbedtls.h")
target_include_directories(ytplay PRIVATE ${CMAKE_CURRENT_LIST_DIR}/dec ${CMAKE_CURRENT_LIST_DIR} ${PICO_LWIP_PATH}/src/apps/altcp_tls
    ${OS}/src ${OS}/pico) # last: this folder's own files win
# the slot is nearly full: every file is built small, the SDK's too, except those that decode, draw or decipher
# (a source's own option comes last, so it wins)
target_compile_options(ytplay PRIVATE -Os -w)
set(BUILTIN ${MBED}/tf-psa-crypto/drivers/builtin/src)
file(GLOB SBC $ENV{PICO_SDK_PATH}/lib/btstack/3rd-party/bluedroid/encoder/srce/*.c) # runs for every second of a song
set_source_files_properties(play.c lcd.c ithread_stub.c ${DEC} PROPERTIES COMPILE_OPTIONS -O3)
set_source_files_properties(${SBC} ${OS}/src/sound.c ${BUILTIN}/aes.c ${BUILTIN}/gcm.c ${BUILTIN}/bignum.c ${BUILTIN}/bignum_core.c
    $ENV{PICO_SDK_PATH}/lib/lwip/src/core/inet_chksum.c PROPERTIES COMPILE_OPTIONS -O2)
target_compile_definitions(ytplay PRIVATE CYW43_CHIPSET_FIRMWARE_INCLUDE_FILE="wifi_fw.h" PICO_BUILD ARMV8 DISABLE_MULTI PICO_HEAP_SIZE=0x800 PICO_MALLOC_PANIC=0 PICO_FLASH_SPI_CLKDIV=2 PICO_EMBED_XIP_SETUP=1
    BT_SMALL PICO_FLASH_BANK_STORAGE_OFFSET=0x30C000) # the paired keyboard, written by picoos
target_link_libraries(ytplay pico_stdlib pico_multicore hardware_clocks hardware_spi hardware_dma hardware_flash hardware_watchdog
    pico_cyw43_arch_lwip_poll pico_rand pico_btstack_classic pico_btstack_sbc_encoder pico_btstack_cyw43)
if(BENCH)
  target_compile_definitions(ytplay PRIVATE BENCH="${BENCH}")
endif()
target_link_options(ytplay PRIVATE -Wl,--undefined=app_label) # picoapp.h
pico_enable_stdio_usb(ytplay 1)
pico_enable_stdio_uart(ytplay 0)
pico_add_extra_outputs(ytplay)
