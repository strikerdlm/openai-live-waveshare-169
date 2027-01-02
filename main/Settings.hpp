#pragma once
#include <cstring>
#include <cstdint>

struct Settings {
    char key[513]{}, ssid[33]{}, password[64]{};
    uint8_t i2s = 0;
    bool wifi_valid() const {
        return *ssid && std::strlen(ssid) <= 32 &&
               std::strlen(password) >= 8 && std::strlen(password) <= 63;
    }
    bool valid() const {
        const size_t n = std::strlen(key);
        if (n < 16 || n > 512 || std::strncmp(key, "sk-", 3) ||
            !wifi_valid() || i2s>1) return false;
        for (size_t i=0; i<n; ++i)
            if (key[i] < 33 || key[i] > 126) return false;
        return true;
    }
};
