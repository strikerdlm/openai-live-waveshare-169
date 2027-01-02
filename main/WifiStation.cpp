#include "WifiStation.hpp"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "nvs_flash.h"

bool load_settings(Settings &settings, bool wifi_only) {
    if (nvs_flash_init_partition("credentials") != ESP_OK) return false;
    nvs_handle_t handle;
    if (nvs_open_from_partition("credentials", "pocket", NVS_READONLY, &handle) != ESP_OK)
        return false;
    size_t ssid = sizeof settings.ssid, password = sizeof settings.password;
    bool ok = nvs_get_str(handle, "ssid", settings.ssid, &ssid) == ESP_OK &&
              nvs_get_str(handle, "password", settings.password, &password) == ESP_OK &&
              settings.wifi_valid();
    if (ok && !wifi_only) {
        size_t key = sizeof settings.key;
        ok = nvs_get_str(handle, "api_key", settings.key, &key) == ESP_OK &&
             nvs_get_u8(handle, "i2s", &settings.i2s) == ESP_OK && settings.valid();
    }
    nvs_close(handle);
    if (!ok) settings = {};
    return ok;
}

void start_wifi_station(const Settings &settings, esp_event_handler_t handler) {
    ESP_ERROR_CHECK(nvs_flash_init());
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    ESP_ERROR_CHECK(esp_netif_create_default_wifi_sta() ? ESP_OK : ESP_ERR_NO_MEM);
    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&init));
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, handler, nullptr));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, ESP_EVENT_ANY_ID, handler, nullptr));
    wifi_config_t config{};
    std::memcpy(config.sta.ssid, settings.ssid, std::strlen(settings.ssid));
    std::memcpy(config.sta.password, settings.password, std::strlen(settings.password));
    config.sta.threshold.authmode = WIFI_AUTH_WPA2_PSK;
    config.sta.pmf_cfg.capable = true;
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &config));
    ESP_ERROR_CHECK(esp_wifi_start());
    ESP_ERROR_CHECK(esp_wifi_set_ps(WIFI_PS_NONE));
}
