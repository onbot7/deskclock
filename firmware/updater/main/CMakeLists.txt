idf_component_register(SRCS "updater.c" "ufont.c"
                       INCLUDE_DIRS "."
                       PRIV_REQUIRES nvs_flash esp_wifi esp_netif esp_http_server app_update spi_flash
                                     esp_lcd esp_driver_gpio esp_driver_spi esp_timer)
