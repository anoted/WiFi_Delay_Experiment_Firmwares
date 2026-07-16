/* Experiment 04 - Interferer beacon flood */
#include <string.h>
#include <stdio.h>

#include "esp_log.h"
#include "esp_mac.h"
#include "nvs_flash.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_random.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define TAG "BeaconFlood"
#define WIFI_CHANNEL 1
#define FLOOD_INTERVAL_MS_MIN 1
#define FLOOD_INTERVAL_MS_MAX 10
#define CUSTOM_OUI_0 0xAB
// ... (rest of the defines)
#define DEVICE_ID_INTERFERER 0xE4

typedef struct
{
// ... (rest of the struct)
    uint8_t device_id;
    uint8_t flood_seq;
} flood_marker_t;

static uint8_t my_mac[6];
static uint8_t beacon_frame[128];
static uint16_t beacon_len = 0;
static uint16_t beacon_seq = 0;

uint8_t tx_mac[6] = {0x02, 0xDE, 0xAD, 0xBE, 0xEF, 0x01};

static void build_beacon(void)
{
// ... (rest of the function)
    uint8_t *p = beacon_frame;
    memset(beacon_frame, 0, sizeof(beacon_frame));

    *p++ = 0x80;
// ...
    beacon_len = (uint16_t)(p - beacon_frame);
}

static void flood_task(void *arg)
{
    uint32_t tx_count = 0;
    uint32_t current_interval_ms = FLOOD_INTERVAL_MS_MIN;
    while (1)
    {
        if ((tx_count % 10) == 0)
        {
            current_interval_ms = (esp_random() % (FLOOD_INTERVAL_MS_MAX - FLOOD_INTERVAL_MS_MIN + 1)) + FLOOD_INTERVAL_MS_MIN;
            ESP_LOGD(TAG, "New interval: %lu ms", (unsigned long)current_interval_ms);
        }

        build_beacon();
        esp_wifi_80211_tx(WIFI_IF_STA, beacon_frame, beacon_len, false);
        tx_count++;

        if ((tx_count % 500) == 0)
        {
            ESP_LOGI(TAG, "Sent %lu flood frames on channel %d", (unsigned long)tx_count, WIFI_CHANNEL);
        }

        vTaskDelay(pdMS_TO_TICKS(current_interval_ms));
    }
}

static void wifi_init(void)
{
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    esp_wifi_init(&cfg);

    esp_wifi_set_storage(WIFI_STORAGE_RAM);
    esp_wifi_set_mode(WIFI_MODE_STA);
    esp_wifi_start();
    vTaskDelay(pdMS_TO_TICKS(2000));

    esp_wifi_get_mac(WIFI_IF_STA, my_mac);
    esp_wifi_set_ps(WIFI_PS_NONE);
    esp_wifi_set_channel(WIFI_CHANNEL, WIFI_SECOND_CHAN_NONE);
}

void app_main(void)
{
    nvs_flash_init();
    esp_netif_init();
    esp_event_loop_create_default();
    wifi_init();

    xTaskCreate(flood_task, "Beacon Flood", 4096, NULL, 5, NULL);
}
