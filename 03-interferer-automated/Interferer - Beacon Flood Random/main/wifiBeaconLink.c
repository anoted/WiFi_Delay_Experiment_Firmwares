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
#define CUSTOM_OUI_1 0xBB
#define CUSTOM_OUI_2 0xCC
#define DEVICE_ID_INTERFERER 0xE4

typedef struct
{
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
    uint8_t *p = beacon_frame;
    memset(beacon_frame, 0, sizeof(beacon_frame));

    // Type/Subtype: Beacon
    *p++ = 0x80;
    *p++ = 0x00;
    *p++ = 0x00;
    *p++ = 0x00;
    
    // Destination: Broadcast
    memset(p, 0xFF, 6);
    p += 6;
    
    // Source
    memcpy(p, tx_mac, 6); 
    p += 6;
    
    // BSSID
    memcpy(p, tx_mac, 6); 
    p += 6;

    // Sequence Control
    uint16_t seq_ctrl = (beacon_seq << 4);
    *p++ = seq_ctrl & 0xFF;
    *p++ = (seq_ctrl >> 8) & 0xFF;
    beacon_seq = (beacon_seq + 1) & 0x0FFF;

    // Fixed Parameters
    memset(p, 0x00, 8); // Timestamp
    p += 8;
    *p++ = 0x64; // Beacon Interval
    *p++ = 0x00;
    *p++ = 0x01; // Capabilities
    *p++ = 0x04;

    // SSID IE
    *p++ = 0x00;
    *p++ = 0x0D;
    memcpy(p, "RF-INTERFERER", 13);
    p += 13;

    // DS IE (Channel)
    *p++ = 0x03;
    *p++ = 0x01;
    *p++ = WIFI_CHANNEL;

    // Custom Vendor Specific IE
    *p++ = 0xDD;
    *p++ = 3 + sizeof(flood_marker_t);
    *p++ = CUSTOM_OUI_0;
    *p++ = CUSTOM_OUI_1;
    *p++ = CUSTOM_OUI_2;

    flood_marker_t marker = {
        .device_id = DEVICE_ID_INTERFERER,
        .flood_seq = (uint8_t)(beacon_seq & 0xFF),
    };
    memcpy(p, &marker, sizeof(marker));
    p += sizeof(marker);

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
        esp_err_t err = esp_wifi_80211_tx(WIFI_IF_STA, beacon_frame, beacon_len, false);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "Error sending beacon: %d (len=%d)", err, beacon_len);
        }
        tx_count++;

        if ((tx_count % 500) == 0)
        {
            ESP_LOGI(TAG, "Sent %lu flood frames on channel %d", (unsigned long)tx_count, WIFI_CHANNEL);
        }

        uint32_t ticks = pdMS_TO_TICKS(current_interval_ms);
        if (ticks == 0) ticks = 1;
        vTaskDelay(ticks);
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
