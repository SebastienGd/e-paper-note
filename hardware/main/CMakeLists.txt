idf_component_register(SRCS "main.c" "panel.c" "render.c" "wifi_setup.c"
                            "setup_portal.c" "setup_protocol.c" "message_model.c" "message_sync.c"
                       INCLUDE_DIRS "."
                       EMBED_TXTFILES "setup.html"
                       PRIV_REQUIRES esp_driver_gpio esp_driver_spi esp_timer
                                     esp_wifi esp_netif esp_event esp_http_server nvs_flash
                                     esp_http_client mbedtls)
