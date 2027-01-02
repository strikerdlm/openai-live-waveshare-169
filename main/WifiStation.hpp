#pragma once
#include "Settings.hpp"
#include "esp_event.h"

bool load_settings(Settings &settings, bool wifi_only);
void start_wifi_station(const Settings &settings, esp_event_handler_t handler);
