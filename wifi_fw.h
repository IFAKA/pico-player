/* The Wi-Fi chip's firmware with Bluetooth (232 KB) is in flash once: inside picoos, at this fixed place (its pico/wifi_fw.h). */
#define CYW43_WIFI_FW_LEN (231077)
#define CYW43_CLM_LEN (984)
const uintptr_t fw_data = 0x100C0000;
