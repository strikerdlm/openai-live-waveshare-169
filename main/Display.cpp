#include "Stripes.hpp"
#include <utility>
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_heap_caps.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_vendor.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

namespace screen {
namespace {
constexpr gpio_num_t dc = GPIO_NUM_4, cs = GPIO_NUM_5, sck = GPIO_NUM_6,
                     mosi = GPIO_NUM_7, reset = GPIO_NUM_8, backlight = GPIO_NUM_15;
static_assert(height + 2*gap == 320);
Pixel *frame, *stripe, *previous;
bool presented;
esp_lcd_panel_handle_t panel;
SemaphoreHandle_t sent;
bool complete(esp_lcd_panel_io_handle_t, esp_lcd_panel_io_event_data_t *, void *) {
    BaseType_t wake = pdFALSE;
    xSemaphoreGiveFromISR(sent, &wake);
    return wake == pdTRUE;
}
} // namespace

void init() {
    ESP_ERROR_CHECK(gpio_set_direction(backlight, GPIO_MODE_OUTPUT));
    ESP_ERROR_CHECK(gpio_set_level(backlight, 0));
    sent = xSemaphoreCreateBinary();
    frame = static_cast<Pixel *>(heap_caps_malloc(width*height*sizeof(Pixel),
                                                 MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    stripe = static_cast<Pixel *>(heap_caps_malloc(width*rows*sizeof(Pixel),
                                                  MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL));
    ESP_ERROR_CHECK(sent && stripe && frame ? ESP_OK : ESP_ERR_NO_MEM);
    previous = static_cast<Pixel *>(heap_caps_malloc(width*height*sizeof(Pixel),
                                                    MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    spi_bus_config_t bus{};
    bus.mosi_io_num = mosi;
    bus.miso_io_num = -1;
    bus.sclk_io_num = sck;
    bus.quadwp_io_num = bus.quadhd_io_num = -1;
    bus.max_transfer_sz = width*rows*sizeof(Pixel);
    ESP_ERROR_CHECK(spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_CH_AUTO));
    esp_lcd_panel_io_spi_config_t spi{};
    spi.dc_gpio_num = dc;
    spi.cs_gpio_num = cs;
    spi.pclk_hz = 40 * 1000 * 1000;
    spi.lcd_cmd_bits = spi.lcd_param_bits = 8;
    spi.trans_queue_depth = 1;
    spi.on_color_trans_done = complete;
    esp_lcd_panel_io_handle_t io;
    ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi(SPI2_HOST, &spi, &io));
    esp_lcd_panel_dev_config_t config{};
    config.reset_gpio_num = reset;
    config.rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB;
    config.bits_per_pixel = 16;
    ESP_ERROR_CHECK(esp_lcd_new_panel_st7789(io, &config, &panel));
    ESP_ERROR_CHECK(esp_lcd_panel_reset(panel));
    ESP_ERROR_CHECK(esp_lcd_panel_init(panel));
    ESP_ERROR_CHECK(esp_lcd_panel_invert_color(panel, true));
    ESP_ERROR_CHECK(esp_lcd_panel_set_gap(panel, 0, gap));
    ESP_ERROR_CHECK(esp_lcd_panel_disp_on_off(panel, true));
}

void present(const View &view) {
    render(frame, view);
    changed_stripes(frame, presented ? previous : nullptr, [](int y, const Pixel *pixels) {
        for (int i=0; i<width*rows; ++i)
            stripe[i] = __builtin_bswap16(pixels[i]);
        ESP_ERROR_CHECK(esp_lcd_panel_draw_bitmap(panel, 0, y, width, y+rows, stripe));
        // esp_lcd returns before DMA is done. Reuse only after the callback.
        ESP_ERROR_CHECK(xSemaphoreTake(sent, pdMS_TO_TICKS(250)) == pdTRUE ? ESP_OK : ESP_ERR_TIMEOUT);
    });
    if (previous) std::swap(frame, previous);
    if (!presented) ESP_ERROR_CHECK(gpio_set_level(backlight, 1));
    presented = true;
}
} // namespace screen
