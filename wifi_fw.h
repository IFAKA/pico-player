/* The Wi-Fi chip's firmware (225 KB) is in flash once: inside picoos, at this fixed place (its pico/wifi_fw.h). */
#define CYW43_WIFI_FW_LEN (224190)
#define CYW43_CLM_LEN (984)
const uintptr_t fw_data = 0x100C0000;
