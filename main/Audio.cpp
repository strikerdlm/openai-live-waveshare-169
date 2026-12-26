#include "Audio.hpp"
#include "Wire.hpp"
#include "driver/i2s_std.h"
#include "driver/usb_serial_jtag.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include <atomic>
#include <algorithm>
#include <cstring>

namespace audio {
namespace {
bool i2s;
i2s_chan_handle_t tx, rx;
bool tx_enabled, rx_enabled;
struct Block { uint8_t epoch; uint16_t size; int16_t pcm[wire::samples]; };
QueueHandle_t mic, speaker;
std::atomic<uint32_t> heartbeat{};
std::atomic<bool> seen{}, privacy{};
std::atomic<uint8_t> generation{};
std::atomic<bool> opened{};
uint32_t now() { return esp_timer_get_time()/1000; }

void usb_worker(void *) {
    wire::Decoder decoder;
    wire::Frame frame;
    uint8_t buffer[1024];
    Block block{};
    uint32_t sent = 0;
    uint8_t last = 255, last_epoch = 0;
    auto handle = [&](char type, uint8_t epoch, const uint8_t *data, size_t n) {
        if (type == 'H') {
            heartbeat = now();
            seen = true;
        } else if (type == 'M' && opened && !privacy && epoch == generation) {
            block.epoch = epoch;
            block.size = n;
            std::memcpy(block.pcm, data, n);
            xQueueSend(mic, &block, 0);
        }
    };
    for (;;) {
        int len = usb_serial_jtag_read_bytes(buffer, sizeof buffer, pdMS_TO_TICKS(4));
        for (int i=0; i<len; ++i) decoder.feed(buffer[i], handle);
        if (!ready()) continue;
        uint8_t state = !opened ? wire::idle : privacy ? wire::muted : wire::capture;
        uint8_t epoch = generation;
        if (last != state || last_epoch != epoch || now()-sent >= 200) {
            size_t n = frame.pack('C', epoch, &state, 1);
            if (usb_serial_jtag_write_bytes(frame.bytes, n, pdMS_TO_TICKS(15)) == int(n)) {
                last = state;
                last_epoch = epoch;
                sent = now();
            }
        }
        if (xQueueReceive(speaker, &block, 0) && opened && block.epoch == epoch) {
            size_t n = frame.pack('S', epoch, block.pcm, block.size);
            usb_serial_jtag_write_bytes(frame.bytes, n, pdMS_TO_TICKS(20));
        }
    }
}

esp_err_t open_i2s() {
    i2s_chan_config_t chan = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    chan.auto_clear = true;
    chan.dma_desc_num = 4;
    chan.dma_frame_num = 240;
    auto err = i2s_new_channel(&chan, &tx, &rx);
    if (err != ESP_OK) return err;
    i2s_std_config_t cfg{};
    cfg.clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(24000);
    cfg.slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_STEREO);
    cfg.gpio_cfg.mclk = I2S_GPIO_UNUSED;
    cfg.gpio_cfg.bclk = GPIO_NUM_18;
    cfg.gpio_cfg.ws = GPIO_NUM_17;
    cfg.gpio_cfg.din = GPIO_NUM_16;
    cfg.gpio_cfg.dout = GPIO_NUM_2;
    if ((err = i2s_channel_init_std_mode(tx, &cfg)) != ESP_OK ||
        (err = i2s_channel_init_std_mode(rx, &cfg)) != ESP_OK ||
        (err = i2s_channel_enable(tx)) != ESP_OK) return err;
    tx_enabled = true;
    if ((err = i2s_channel_enable(rx)) == ESP_OK) rx_enabled = true;
    return err;
}
} // namespace

void init(bool external_i2s) {
    i2s = external_i2s;
    if (i2s) return;
    usb_serial_jtag_driver_config_t config = USB_SERIAL_JTAG_DRIVER_CONFIG_DEFAULT();
    config.rx_buffer_size = config.tx_buffer_size = 4096;
    ESP_ERROR_CHECK(usb_serial_jtag_driver_install(&config));
    mic = xQueueCreate(4, sizeof(Block));
    speaker = xQueueCreate(5, sizeof(Block));
    ESP_ERROR_CHECK(mic && speaker ? ESP_OK : ESP_ERR_NO_MEM);
    ESP_ERROR_CHECK(xTaskCreate(usb_worker, "usb_audio", 8192, nullptr, 6, nullptr)
                    == pdPASS ? ESP_OK : ESP_ERR_NO_MEM);
}

bool ready() { return i2s || (seen && now() - heartbeat.load() < 1500); }

void mute(bool value) {
    if (privacy.exchange(value) != value) ++generation;
}

esp_err_t open(void *) {
    if (!ready()) return ESP_ERR_INVALID_STATE;
    if (i2s) {
        esp_err_t err = open_i2s();
        if (err != ESP_OK) { close(nullptr); return err; }
    } else {
        xQueueReset(mic);
        xQueueReset(speaker);
    }
    ++generation;
    opened = true;
    return ESP_OK;
}

void close(void *) {
    opened = false;
    ++generation;
    if (rx_enabled) i2s_channel_disable(rx);
    if (tx_enabled) i2s_channel_disable(tx);
    if (rx) i2s_del_channel(rx);
    if (tx) i2s_del_channel(tx);
    rx = tx = nullptr;
    tx_enabled = rx_enabled = false;
}

esp_err_t read(void *, int16_t *dst, size_t count) {
    if (count != wire::samples) return ESP_ERR_INVALID_SIZE;
    if (!i2s) {
        Block block{};
        if (xQueueReceive(mic, &block, pdMS_TO_TICKS(20)) &&
            !privacy && block.epoch == generation) {
            std::memcpy(dst, block.pcm, count*sizeof(*dst));
        } else std::fill_n(dst, count, 0);
        return ESP_OK;
    }
    static int32_t slots[wire::samples*2];
    size_t received = 0;
    if (i2s_channel_read(rx, slots, sizeof slots, &received, 100) != ESP_OK ||
        received != sizeof slots) return ESP_ERR_TIMEOUT;
    for (size_t i=0; i<count; ++i) dst[i] = wire::microphone(slots[2*i]);
    if (privacy) std::fill_n(dst, count, 0);
    return ESP_OK;
}

esp_err_t write(void *, const int16_t *src, size_t count) {
    if (count > 21*wire::samples) return ESP_ERR_INVALID_SIZE;
    const uint32_t start = now();
    while (count) {
        if (now() - start > 800) return ESP_ERR_TIMEOUT;
        size_t n = std::min(count, wire::samples);
        if (i2s) {
            static int32_t slots[wire::samples*2];
            for (size_t i=0; i<n; ++i)
                slots[2*i] = slots[2*i+1] = wire::speaker(src[i]);
            size_t sent = 0, bytes = n*2*sizeof(int32_t);
            if (i2s_channel_write(tx, slots, bytes, &sent, 100) != ESP_OK ||
                sent != bytes) return ESP_ERR_TIMEOUT;
        } else {
            Block block{};
            block.epoch = generation;
            block.size = n*sizeof(*src);
            std::memcpy(block.pcm, src, block.size);
            if (!xQueueSend(speaker, &block, pdMS_TO_TICKS(70))) return ESP_ERR_TIMEOUT;
            // The host's serial link can accept samples faster than a DAC.
            vTaskDelay(pdMS_TO_TICKS((n+23)/24));
        }
        count -= n;
        src += n;
    }
    return ESP_OK;
}
} // namespace audio
