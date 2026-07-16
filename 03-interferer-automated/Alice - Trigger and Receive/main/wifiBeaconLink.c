/* This is Alice/NN, the rssi trigger! */
#include <string.h>
#include <stdbool.h>

#include <stdio.h>
#include "esp_log.h"

#include "nvs_flash.h"

#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_mac.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "esp_timer.h"

/* ========= USER CONFIG ========= */

#define DEVICE_ID_TRIGGER   0x01
#define DEVICE_ID_RESPONDER 0x02

// CHANGE THIS PER DEVICE
#define TAG "Trigger"
#define DEVICE_ID DEVICE_ID_TRIGGER

#define WIFI_CHANNEL 1 //4 stable - no interference
static int g_beacon_interval_ms = 25;
static uint32_t g_bob_delay_us = 0;
static uint32_t g_cycle_count = 0;

#define CUSTOM_OUI_0 0xAA
#define CUSTOM_OUI_1 0xBB
#define CUSTOM_OUI_2 0xCC

/* ================================= */

typedef struct {
    uint8_t device_id;
    int8_t  last_rssi;
    uint8_t seq;
    uint32_t bob_delay_us;
    int64_t start_time;
} __attribute__((packed)) telemetry_t;

static uint8_t beacon_frame[128];
static uint16_t beacon_len = 0;

// Global sequence number (12-bit)
static uint16_t beacon_seq = 0;

static int8_t measured_rssi = -100;

// Print queue structures
typedef struct {
    int8_t remote_rssi;
    int8_t local_rssi;
    int64_t cb_duration;
    int64_t rx_interval;
    int64_t last_trigger_time;
} print_msg_t;

static QueueHandle_t print_queue;

uint8_t my_mac[6];
static int64_t g_last_trigger_time = 0;
/* =============================== */
/*        BEACON BUILDER          */
/* =============================== */
static void dump_hex(const uint8_t *buf, uint16_t len)
{
    printf("---- Dump (%u bytes) ----\n", len);

    for (int i = 0; i < len; i++) {
        printf("%02X ", buf[i]);

        // New line every 16 bytes
        if ((i + 1) % 32 == 0)
            printf("\n");
    }

    if (len % 16 != 0)
        printf("\n");

    printf("-----------------------------\n");
}

void build_beacon()
{
    uint8_t *p = beacon_frame;

    // Frame Control (Beacon)
    *p++ = 0x80;
    *p++ = 0x00;

    // Duration
    *p++ = 0x00; *p++ = 0x00;

    // Destination (broadcast)
    memset(p, 0xFF, 6); p += 6;

    // Source MAC
    memcpy(p, my_mac, 6); p += 6;

    // BSSID
    memcpy(p, my_mac, 6); p += 6;

    // Sequence control: fragment=0, seq=beacon_seq
    uint16_t seq_ctrl = (beacon_seq << 4);   // seq in bits 4-15, fragment=0
    *p++ = seq_ctrl & 0xFF;                  // lower byte
    *p++ = (seq_ctrl >> 8) & 0xFF;           // upper byte

    beacon_seq = (beacon_seq + 1) & 0xFFF;   // wrap 12-bit seq

    // Timestamp
    memset(p, 0x00, 8); p += 8;

    // Beacon interval (100 TU)
    *p++ = 0x64; *p++ = 0x00;

    // Capability
    *p++ = 0x01; *p++ = 0x04;

    // Vendor IE
    *p++ = 0xDD;
    *p++ = 3 + sizeof(telemetry_t);
    *p++ = CUSTOM_OUI_0;
    *p++ = CUSTOM_OUI_1;
    *p++ = CUSTOM_OUI_2;

    // Telemetry
    // Note: We only transmit the first 3 bytes (device_id, last_rssi, seq)
    telemetry_t t = {
        .device_id = DEVICE_ID,
        .last_rssi = measured_rssi,
        .seq       = beacon_seq & 0xFF,   // optional: include seq in telemetry
        .bob_delay_us = g_bob_delay_us
    };
    memcpy(p, &t, sizeof(t));
    p += sizeof(t);

    beacon_len = p - beacon_frame;
}

/* =============================== */
/*        TX TASK                 */
/* =============================== */

void trigger_task(void *arg)
{
    int64_t last_beacon_time = esp_timer_get_time();

    while (1) {
        int64_t current_time = esp_timer_get_time();

        if (current_time - last_beacon_time >= (g_beacon_interval_ms * 1000)) {
            last_beacon_time = current_time;
            g_last_trigger_time = current_time;

            build_beacon();
            // dump_hex(beacon_frame, beacon_len);
            esp_wifi_80211_tx(WIFI_IF_STA,
                              beacon_frame,
                              beacon_len,
                              false);
            // Icrease beacon interval every 200 beacons
            if (beacon_seq % 200 == 0) {
                g_beacon_interval_ms += 25;
                if (g_beacon_interval_ms > 150) {
                    g_beacon_interval_ms = 25;
                    g_cycle_count++;
                    if (g_cycle_count >= 3) {
                        g_cycle_count = 0;
                        g_bob_delay_us += 12500;
                        if (g_bob_delay_us > 100000) {
                            g_bob_delay_us = 0;
                        }
                    }
                }
                printf("======================================== %dms | Bob: %.1fms\n", g_beacon_interval_ms, g_bob_delay_us / 1000.0);
            }
        }

        // vTaskDelay(pdMS_TO_TICKS(BEACON_INTERVAL_MS));
        vTaskDelay(1);
    }
}

/* =============================== */
/*        PRINT TASK              */
/* =============================== */

void print_task(void *arg)
{
    print_msg_t msg;
    while (1) {
        if (xQueueReceive(print_queue, &msg, portMAX_DELAY)) {
            printf("%d  %d  | cb:%lldus trigger_interval:%lldus trigger_to_reply:%lldus\n",
                   msg.remote_rssi, msg.local_rssi, msg.cb_duration, msg.rx_interval, 
                   (msg.last_trigger_time == 0) ? 0 : (esp_timer_get_time() - msg.last_trigger_time));
        }
    }
}

/* =============================== */
/*        RX CALLBACK             */
/* =============================== */

static void wifi_sniffer_cb(void *buf, wifi_promiscuous_pkt_type_t type)
{
    int64_t start_time = esp_timer_get_time();
    static int64_t last_rx_finish_time = 0;

    if (type != WIFI_PKT_MGMT)
        return;

    const wifi_promiscuous_pkt_t *pkt = buf;
    const uint8_t *frame = pkt->payload;

    uint8_t subtype = (frame[0] & 0xF0) >> 4;
    if (subtype != 8)
        return; // not beacon

    int len = pkt->rx_ctrl.sig_len;

    // Skip our own beacon
    if (memcmp(&frame[10], my_mac, 6) == 0)
        return;

    // Search Vendor IE
    for (int i = 36; i < len - 6; i++) {

        if (frame[i] == 0xDD) {

            if (frame[i+2] == CUSTOM_OUI_0 &&
                frame[i+3] == CUSTOM_OUI_1 &&
                frame[i+4] == CUSTOM_OUI_2) {

                telemetry_t *t =
                    (telemetry_t *)&frame[i+5];
                measured_rssi = pkt->rx_ctrl.rssi;
                
                int64_t end_time = esp_timer_get_time();

                // Record for print task via queue
                print_msg_t msg = {
                    .remote_rssi = t->last_rssi,
                    .local_rssi = measured_rssi,
                    .cb_duration = end_time - start_time,
                    .rx_interval = (last_rx_finish_time == 0) ? 0 : (end_time - last_rx_finish_time),
                    .last_trigger_time = g_last_trigger_time
                };
                
                last_rx_finish_time = end_time;

                BaseType_t high_task_wakeup = pdFALSE;
                if (xQueueSendFromISR(print_queue, &msg, &high_task_wakeup) == pdTRUE) {
                    if (high_task_wakeup) {
                        portYIELD_FROM_ISR();
                    }
                }

                return;
            }
        }
    }
}

/* =============================== */
/*          WIFI INIT             */
/* =============================== */

void wifi_init(void)
{
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    esp_wifi_init(&cfg);

    esp_wifi_set_storage(WIFI_STORAGE_RAM);
    esp_wifi_set_mode(WIFI_MODE_STA);
    esp_wifi_start();
    vTaskDelay(pdMS_TO_TICKS(2000));

    esp_wifi_get_mac(WIFI_IF_STA, my_mac);
    dump_hex(my_mac, 6);

    esp_wifi_set_ps(WIFI_PS_NONE);
    esp_wifi_set_channel(WIFI_CHANNEL, WIFI_SECOND_CHAN_NONE);
    wifi_promiscuous_filter_t filter = {
        .filter_mask = WIFI_PROMIS_FILTER_MASK_MGMT
    };
    esp_wifi_set_promiscuous_filter(&filter);
    esp_wifi_set_promiscuous_rx_cb(wifi_sniffer_cb);
    esp_wifi_set_promiscuous(true);
}

/* =============================== */
/*            MAIN                */
/* =============================== */

void app_main(void)
{
    nvs_flash_init();
    esp_netif_init();
    esp_event_loop_create_default();

    wifi_init();

    print_queue = xQueueCreate(10, sizeof(print_msg_t));
    
    xTaskCreate(print_task,
                "Print Task",
                2048,           // Stack size (bytes) - RAM
                NULL,
                2,              // Higher number - higher priority, so print task can preempt trigger task
                NULL);

    xTaskCreate(trigger_task,
                "RSSI Trigger",
                4096,           // Stack size (bytes) - RAM - needs more stack for Wi-Fi operations
                NULL,
                5,              // Higher number - higher priority, so print task can preempt trigger task
                NULL);
}
