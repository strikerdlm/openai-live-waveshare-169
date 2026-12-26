#pragma once
#include "esp_err.h"
#include <cstddef>
#include <cstdint>

namespace audio {
void init(bool external_i2s);
bool ready();
void mute(bool muted);
esp_err_t open(void *);
void close(void *);
esp_err_t read(void *, int16_t *samples, size_t count);
esp_err_t write(void *, const int16_t *samples, size_t count);
} // namespace audio
