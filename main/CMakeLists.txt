idf_component_register(SRCS "main.cpp" "ui.cpp" "rf_s3.c" "rf_ws.c"
                       REQUIRES esp_netif esp_phy esp_wifi nvs_flash esp_rom esp_timer esp_hw_support esp_event app_update esp_partition esp_system
                                LovyanGFX esp_lcd driver)
