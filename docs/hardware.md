# Hardware and pin assignments

The target is the [non-touch ESP32-S3-LCD-1.69](https://docs.waveshare.com/ESP32-S3-LCD-1.69), SKU 27932. Check the label and 12-pin connector before attaching a module. Both the [original drawing](https://files.waveshare.net/wiki/ESP32-S3-LCD-1.69/ESP32-S3-LCD-1.69.pdf) and [V2 drawing](https://files.waveshare.com/wiki/ESP32-S3-LCD-1.69/ESP32-S3-LCD-1.69_V2.pdf) show the same LCD signal group and P2 contacts used below. The manufacturer describes different buzzer, power and RTC wiring across revisions in its [wiki](https://www.waveshare.com/wiki/ESP32-S3-LCD-1.69). The app leaves those pins alone. Use USB power for the first test. Battery latching, deep sleep, touch and buzzer output are outside this port.

## Display

| LCD signal | DC | CS | SCLK | MOSI | RST | BL |
| --- | --- | --- | --- | --- | --- | --- |
| ESP32-S3 GPIO | 4 | 5 | 6 | 7 | 8 | 15 |

The [Waveshare LCD example](https://docs.waveshare.com/ESP32-Peripheral-Tutorials/Display/LCD) specifies a 20-row offset for this 240 × 280 window in 240 × 320 ST7789V2 RAM. [Display.cpp](../main/Display.cpp) sets a 0,20 gap, RGB order, inversion, portrait layout and 40 MHz SPI. It swaps pixels into a ten-row DMA buffer and waits for [transfer completion](https://docs.espressif.com/projects/esp-idf/en/release-v5.5/esp32s3/api-reference/peripherals/lcd/index.html) before reuse. The main RGB565 frame uses 134,400 bytes of PSRAM. GPIO0 is active-low BOOT.

[Screen.cpp](../main/Screen.cpp) wraps by glyph advance and follows the newest speaker, including overlapping transcript blocks. It shows the latest four lines. The fonts cover ASCII, Latin-1 and Latin Extended-A, including Spanish. Unsupported symbols fall back to a question mark. The bars react to mic peak in Live and sound check modes. They are decorative in other modes.

## Optional standalone audio

Disconnect all power before wiring. Use [P2 pin numbering](https://docs.waveshare.com/assets/images/ESP32-S3-LCD-1.69_240718_001-174b238ceab5a3e7f12209665a054bd5.webp) and confirm continuity against your board. Cable colors can vary. Only use 3.3 V logic at ESP32 pins.

| P2 contact | Board | INMP441 breakout | MAX98357A breakout |
| --- | --- | --- | --- |
| 1 | GPIO18 | SCK | BCLK |
| 2 | GPIO17 | WS | LRC / LRCLK |
| 3 | GPIO16 | SD output | — |
| 5 | GPIO2 | — | DIN |
| 10 | 3V3 | VDD | — |
| 11 | GND | GND and L/R | GND and common supply ground |

- Use an [INMP441](https://invensense.tdk.com/wp-content/uploads/2015/02/INMP441.pdf) module with decoupling and enable asserted. Tie L/R low for the left slot. Never apply 5 V to the microphone.
- Power the [MAX98357A](https://learn.adafruit.com/adafruit-max98357-i2s-class-d-mono-amp?view=all) from a suitable independent regulated 5 V supply with common ground. Keep that positive rail separate from the board and USB supply. Use the breakout's enabled default. Connect an appropriately rated 8 Ω speaker only between OUT+ and OUT−. Neither speaker terminal goes to ground or to a headset.
- Leave P2 pin 4 (GPIO3), the shared I²C bus, UART and VBUS unused. Start at low volume and separate mic and speaker. There is no acoustic echo canceller.
- [Audio.cpp](../main/Audio.cpp) uses [ESP-IDF standard full-duplex I²S](https://docs.espressif.com/projects/esp-idf/en/release-v5.5/esp32s3/api-reference/peripherals/i2s.html), 24 kHz, two 32-bit Philips slots, shared clocks, 1.536 MHz BCLK. The mic gets approximately 12 dB gain with saturation. Mono output is duplicated with about 18 dB attenuation. I²S devices have no presence check. A successful driver start cannot verify wiring.

## USB audio

The default uses the board's [USB Serial/JTAG controller](https://docs.espressif.com/projects/esp-idf/en/release-v5.5/esp32s3/api-guides/usb-serial-jtag-console.html) on GPIO19/20. Run the bridge on a trusted computer with the correct board connected. This is a framed serial protocol and requires the bridge. Console logs stay on UART0. Do not run a serial monitor on the same port.

The wire format is `PL1`, one type byte, one generation byte, little-endian uint16 payload length, payload, then CRC-16/XMODEM in little-endian order over the preceding bytes. Host heartbeats (H) arrive every 250 ms. The board sends control (C) on changes and every 200 ms. Microphone (M) frames hold 480 signed 16-bit samples. Speaker (S) frames may be shorter. Stale generations are discarded. The host closes its input on mute or after one second without control. The board treats 1.5 seconds without heartbeat as a lost bridge. CRC detects transmission errors and provides no authentication. The computer and USB link have access to raw audio.
