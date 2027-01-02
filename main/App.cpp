#include "Session.hpp"
#include "WifiStation.hpp"
#include "WifiSignal.hpp"
#include "driver/gpio.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif_sntp.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "live_esp32.h"
#include <atomic>
#include <cstdio>
#include <cstring>

namespace {
using screen::Mode;
constexpr gpio_num_t boot = GPIO_NUM_0;
Settings settings;
std::atomic<bool> online{}, timed{};
std::atomic<uint32_t> associated{};
std::atomic<uint32_t> losses{};

void network(void *, esp_event_base_t base, int32_t id, void *) {
    if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        live_esp32_network_changed(true);
        online = true;
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_CONNECTED) {
        associated = uint32_t(esp_timer_get_time()/1000) | 1u;
    } else if ((base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) ||
               (base == IP_EVENT && id == IP_EVENT_STA_LOST_IP)) {
        online = false;
        associated = 0;
        ++losses;
        live_esp32_network_changed(false);
    }
}

void connect_wifi() {
    start_wifi_station(settings, network);
    esp_sntp_config_t clock = ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
    clock.sync_cb = [](timeval *) { timed = true; };
    ESP_ERROR_CHECK(esp_netif_sntp_init(&clock));
}

// Allows local Opus tests on an unprovisioned unit. No HTTP transport exists here.
esp_err_t offline(void *, bool, const char *, char *, size_t, size_t *, int *) {
    return ESP_ERR_INVALID_STATE;
}

void init_sdk(bool configured, sound_check::Meter &meter) {
    static live_esp32_config_t cfg{};
    if (configured) cfg.api_key = settings.key;
    else cfg.exchange_sdp = offline;
    cfg.model = "gpt-live-1.2";
    cfg.responses_model = "gpt-6-luna";
    cfg.instructions = "You are a compact voice assistant. Reply in the user's language. "
                       "Use short conversational sentences that fit on a small display. "
                       "Delegate questions that require reasoning to the backend.";
    cfg.wake_on_speech = true;
    cfg.idle_timeout_s = 30;
    cfg.audio_open = audio::open;
    cfg.audio_close = audio::close;
    cfg.context = &meter;
    cfg.read = [](void *context, int16_t *pcm, size_t count) {
        auto err = audio::read(context, pcm, count);
        if (err == ESP_OK) static_cast<sound_check::Meter *>(context)->observe(pcm, count);
        return err;
    };
    cfg.write = audio::write;
    ESP_ERROR_CHECK(live_esp32_init(&cfg));
}

} // namespace

extern "C" void app_main() {
    esp_log_level_set("LiveVoice", ESP_LOG_NONE);
    esp_log_level_set("wifi", ESP_LOG_WARN);
    ESP_ERROR_CHECK(gpio_set_direction(boot, GPIO_MODE_INPUT));
    ESP_ERROR_CHECK(gpio_set_pull_mode(boot, GPIO_PULLUP_ONLY));
    screen::init();
    const bool configured = load_settings(settings, false);
    audio::init(settings.i2s);
    static Session session;
    init_sdk(configured, session.meter);
    if (configured) connect_wifi();
    Button button;
    session.configured = configured;
    session.i2s = settings.i2s;
    WifiMonitor wifi;
    uint32_t retry = 0, refresh = 0;
    Mode last = Mode::Setup;
    for (;;) {
        uint32_t now = esp_timer_get_time()/1000;
        if (configured && !online && int32_t(now-retry) >= 0) {
            const uint32_t joined = associated;
            if (!joined) {
                esp_wifi_connect();
                retry = now + 6000;
            } else if (int32_t(now-joined) >= 30000) {
                // Retry after an association with no DHCP lease.
                esp_wifi_disconnect();
                retry = now + 1000;
            }
        }
        session.online = online;
        session.timed = timed;
        session.losses = losses;
        const Press input = button.update(!gpio_get_level(boot), now);
        session.update(input, now, button.engaged());
        auto v = session.view(now);
        if (v.mode != last || int32_t(now-refresh) >= 0) {
            v.signal = &wifi.update(v.wifi, session.losses, now, [] {
                int dbm = 0;
                return esp_wifi_sta_get_rssi(&dbm) == ESP_OK ? dbm : 0;
            });
            screen::present(v);
            refresh = now + (v.mode == Mode::Check ? 50 : session.running ? screen::call_refresh_ms : 1000);
            last = v.mode;
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}
