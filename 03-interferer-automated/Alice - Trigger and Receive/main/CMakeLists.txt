idf_component_register(
    SRCS "wifiBeaconLink.c"
    INCLUDE_DIRS "."
    REQUIRES esp_event esp_wifi esp_netif nvs_flash esp_http_client driver esp_timer
)
