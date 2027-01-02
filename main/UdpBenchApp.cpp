#include "UdpBenchDisplay.hpp"
#include "UdpReceiver.hpp"
#include "WifiStation.hpp"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "sdkconfig.h"
#include <arpa/inet.h>
#include <atomic>
#include <cstdio>
#include <sys/socket.h>
#include <unistd.h>

namespace {
enum class Display { Idle, Normal, Frozen };
QueueHandle_t commands;
SemaphoreHandle_t applied;
std::atomic<uint32_t> ip{}, epoch{}, presentations{};
std::atomic<uint32_t> joined_tick{};

void network(void *, esp_event_base_t base, int32_t id, void *data) {
    if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip = static_cast<ip_event_got_ip_t *>(data)->ip_info.ip.addr;
        ++epoch;
    } else if ((base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) ||
               (base == IP_EVENT && id == IP_EVENT_STA_LOST_IP)) {
        ip = 0;
        ++epoch;
        if (base == WIFI_EVENT) joined_tick = 0;
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_CONNECTED) {
        joined_tick = uint32_t(xTaskGetTickCount()) | 1u;
    }
}

udp_bench::Radio sample_radio() {
    wifi_ap_record_t ap{};
    const auto current_epoch = epoch.load();
    if (esp_wifi_sta_get_ap_info(&ap) != ESP_OK) return {0, 0, current_epoch};
    return {ap.rssi, ap.primary, current_epoch};
}

void set_display(Display mode) {
    xQueueSend(commands, &mode, portMAX_DELAY);
    xSemaphoreTake(applied, portMAX_DELAY);
}

void receiver(void *) {
    const udp_bench::Board board{
        CONFIG_SPIRAM_SPEED,
        [](bool redraw) { set_display(redraw ? Display::Normal : Display::Frozen); },
        []() { set_display(Display::Idle); return unsigned(presentations.load()); },
        sample_radio};
    const int server = udp_bench::listen_control(udp_bench::control_port);
    ESP_ERROR_CHECK(server >= 0 ? ESP_OK : ESP_FAIL);
    for (;;) {
        sockaddr_in peer{};
        socklen_t length = sizeof peer;
        const int client = accept(server, reinterpret_cast<sockaddr *>(&peer), &length);
        if (client >= 0) {
            udp_bench::receive_trial(client, peer, board);
            close(client);
        } else vTaskDelay(pdMS_TO_TICKS(100));
    }
}

void idle_screen(const char *detail, bool online) {
    screen::View view{screen::Mode::UdpBench};
    view.wifi = online;
    view.detail = detail;
    screen::present(view);
}

} // namespace

extern "C" void app_main() {
    screen::init();
    Settings settings;
    if (!load_settings(settings, true)) {
        idle_screen("Prepare Wi-Fi credentials with provision.py --wifi-only.", false);
        return;
    }
    commands = xQueueCreate(1, sizeof(Display));
    applied = xSemaphoreCreateBinary();
    ESP_ERROR_CHECK(commands && applied ? ESP_OK : ESP_ERR_NO_MEM);
    start_wifi_station(settings, network);
    ESP_ERROR_CHECK(xTaskCreate(receiver, "udp_receive", 6144, nullptr, 5, nullptr) == pdPASS
                    ? ESP_OK : ESP_ERR_NO_MEM);

    Display mode = Display::Idle;
    uint32_t shown_ip = UINT32_MAX;
    udp_bench::CallDisplay display;
    TickType_t next = xTaskGetTickCount(), retry = next;
    for (;;) {
        const auto now = xTaskGetTickCount();
        if (!ip && int32_t(now - retry) >= 0) {
            const uint32_t joined = joined_tick.load();
            if (!joined) {
                esp_wifi_connect();
                retry = now + pdMS_TO_TICKS(6000);
            } else if (int32_t(now - joined) >= int32_t(pdMS_TO_TICKS(30000))) {
                // Restart association when DHCP failed to supply an address.
                esp_wifi_disconnect();
                retry = now + pdMS_TO_TICKS(1000);
            }
        }
        if (mode == Display::Idle && ip != shown_ip) {
            shown_ip = ip.load();
            in_addr address{shown_ip};
            char host[INET_ADDRSTRLEN]{}, detail[80];
            inet_ntop(AF_INET, &address, host, sizeof host);
            std::snprintf(detail, sizeof detail, "%s  |  PSRAM %d MHz", host, CONFIG_SPIRAM_SPEED);
            idle_screen(shown_ip ? detail : "Joining the saved Wi-Fi network.", shown_ip != 0);
        }
        const int32_t remaining = int32_t(next - xTaskGetTickCount());
        Display request;
        if (xQueueReceive(commands, &request, remaining > 0 ? remaining : 0)) {
            mode = request;
            if (mode == Display::Idle) {
                presentations = display.presentations;
                shown_ip = UINT32_MAX;
            } else {
                display.begin(mode == Display::Normal, screen::present);
            }
            next = xTaskGetTickCount() + pdMS_TO_TICKS(screen::call_refresh_ms);
            xSemaphoreGive(applied);
        } else {
            next = xTaskGetTickCount() + pdMS_TO_TICKS(screen::call_refresh_ms);
            if (mode != Display::Idle) display.refresh(screen::present);
        }
    }
}
