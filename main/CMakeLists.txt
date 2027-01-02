if(CONFIG_POCKET_UDP_BENCH)
    set(app_sources "UdpBenchApp.cpp" "UdpReceiver.cpp")
else()
    set(app_sources "App.cpp" "Audio.cpp")
endif()
idf_component_register(SRCS ${app_sources} "WifiStation.cpp" "Display.cpp" "Screen.cpp"
    INCLUDE_DIRS "."
    REQUIRES live_esp32 esp_wifi esp_event esp_netif nvs_flash esp_timer esp_lcd lwip
             esp_driver_gpio esp_driver_i2s esp_driver_usb_serial_jtag esp_driver_spi)
if(NOT CMAKE_BUILD_EARLY_EXPANSION)
    include("../tools/render_assets.cmake")
    pocket_render_assets(${COMPONENT_LIB})
    target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Wno-missing-field-initializers)
endif()
