/* This is Bob/AM, the rssi responder! */
#include <string.h>
#include <stdio.h>
#include "esp_log.h"
#include "esp_mac.h"

#include "nvs_flash.h"



#include "esp_system.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "esp_event.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"

#define DEVICE_ID_TRIGGER 0x01
#define DEVICE_ID_RESPONDER 0x02

// CHANGE THIS PER DEVICE
#define TAG "Responder"
#define DEVICE_ID DEVICE_ID_RESPONDER

#define WIFI_CHANNEL 1      // 4 stable - no interference
#define RESP_DELAY_US 100000 // x us, verify the trigger frequency to make sure this is reasonalbe
#define RESPONDER_QUEUE_LEN 10

#define CUSTOM_OUI_0 0xAA
#define CUSTOM_OUI_1 0xBB
#define CUSTOM_OUI_2 0xCC

////////////////////////////////////////////////////////////////////////////
// Increase delay
// Change movement
// C6 single core - multi-tasks
// S3/C3 dual core - tasks - multi-task impact on timing
// Signal Interference -- with other esp32
// block/reflect/reflector - distance between devices (12.5 cm 2.4GHz) -
// Attacker - eavesdropping - half the wavelength to the target - 6.25 cm (2.5 inch)
//
////////////////////////////////////////////////////////////////////////////

typedef struct
{
    uint8_t device_id;
    int8_t last_rssi;
    uint8_t seq;
    uint32_t bob_delay_us;
    int64_t callback_start_time;
    int64_t check_pass_time;
} __attribute__((packed)) telemetry_t;

static uint8_t beacon_frame[128];
static uint16_t beacon_len = 0;

// Global sequence number (12-bit)
static uint16_t beacon_seq = 0;

static int8_t measured_rssi = -100;
static uint32_t g_current_bob_delay_us = 0;
uint8_t last_trigger_seq = 0;
uint8_t my_mac[6];

typedef struct
{
    int64_t callback_duration;
    int64_t drain_duration;
    int64_t interval_duration;
    int64_t handover_duration;
} timing_msg_t;

static QueueHandle_t timing_queue;
static QueueHandle_t responder_queue;
static TaskHandle_t responder_task_handle = NULL;
static bool timing_queue_enabled = false;

static void dump_hex(const uint8_t *buf, uint16_t len)
{
    printf("---- Dump (%u bytes) ----\n", len);

    for (int i = 0; i < len; i++)
    {
        printf("%02X ", buf[i]);

        // New line every 16 bytes
        if ((i + 1) % 32 == 0)
            printf("\n");
    }

    if (len % 16 != 0)
        printf("\n");

    printf("-----------------------------\n");
}

/* =========================================
   Build Beacon Frame
   ========================================= */
void build_beacon()
{
    uint8_t *p = beacon_frame;

    // Frame Control (Beacon)
    *p++ = 0x80;
    *p++ = 0x00;

    // Duration
    *p++ = 0x00;
    *p++ = 0x00;

    // Destination (broadcast)
    memset(p, 0xFF, 6);
    p += 6;

    // Source MAC
    memcpy(p, my_mac, 6);
    p += 6;

    // BSSID
    memcpy(p, my_mac, 6);
    p += 6;

    // Sequence control: fragment=0, seq=beacon_seq
    uint16_t seq_ctrl = (beacon_seq << 4); // seq in bits 4-15, fragment=0
    *p++ = seq_ctrl & 0xFF;                // lower byte
    *p++ = (seq_ctrl >> 8) & 0xFF;         // upper byte

    beacon_seq = (beacon_seq + 1) & 0xFFF; // wrap 12-bit seq

    // Timestamp
    memset(p, 0x00, 8);
    p += 8;

    // Beacon interval (100 TU)
    *p++ = 0x64;
    *p++ = 0x00;

    // Capability
    *p++ = 0x01;
    *p++ = 0x04;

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
        .seq = last_trigger_seq & 0xFF, // optional: include seq in telemetry
        .bob_delay_us = g_current_bob_delay_us
    };
    memcpy(p, &t, sizeof(t));
    p += sizeof(t);

    beacon_len = p - beacon_frame;
}

/* =========================================
   Timing Task
   ========================================= */
static void timing_task(void *arg)
{
    timing_msg_t msg;
    while (1)
    {
        if (xQueueReceive(timing_queue, &msg, portMAX_DELAY))
        {
            printf("Timing: cb:%lldus handover:%lldus drain:%lldus interval:%lldus\n",
                   msg.callback_duration, msg.handover_duration, msg.drain_duration, msg.interval_duration);
        }
    }
}

/* =========================================
   Wi-Fi Promiscuous Callback
   ========================================= */
static void wifi_sniffer_cb(void *buf, wifi_promiscuous_pkt_type_t type)
{
    int64_t start_time = esp_timer_get_time();
    if (type != WIFI_PKT_MGMT)
        return;

    const wifi_promiscuous_pkt_t *pkt = (wifi_promiscuous_pkt_t *)buf;
    const uint8_t *frame = pkt->payload;
    int len = pkt->rx_ctrl.sig_len;

    // Only beacon frames
    uint8_t subtype = (frame[0] & 0xF0) >> 4;
    if (subtype != 8)
        return;

    // Ignore own frame
    if (memcmp(&frame[10], my_mac, 6) == 0)
        return;

    // Search Vendor IE
    int i = 36;
    if (frame[i] == 0xDD)
    {
        if (frame[i + 2] == CUSTOM_OUI_0 &&
            frame[i + 3] == CUSTOM_OUI_1 &&
            frame[i + 4] == CUSTOM_OUI_2)
        {
            // Extract sequence number from last byte of frame
            uint8_t seq = frame[i + 7];

            // Suppress retransmissions in ISR
            if (seq == last_trigger_seq) { // This never triggers (as far as I can see)
                // printf("DuplicateSq:%d, ignoring\n", seq);
                return;             // check if there is retransmission by commenting this -- if there is
            }
            last_trigger_seq = seq; // update immediately

            telemetry_t *t_in = (telemetry_t *)&frame[i + 5];

            // dump_hex(frame, len);

            // Push event to queue
            telemetry_t evt;
            evt.device_id = t_in->device_id;
            evt.last_rssi = pkt->rx_ctrl.rssi;
            evt.seq = seq;
            evt.bob_delay_us = t_in->bob_delay_us;
            evt.callback_start_time = start_time;
            evt.check_pass_time = esp_timer_get_time();

            BaseType_t hp = pdFALSE;
            xQueueSendFromISR(responder_queue, &evt, &hp);
            if (responder_task_handle)
            {
                // Notify responder task
                vTaskNotifyGiveFromISR(responder_task_handle, &hp);
            }
            // Notify responder task
            // vTaskNotifyGiveFromISR(responder_task_handle, &hp);
            if (hp)
                portYIELD_FROM_ISR();

            return;
        }
    }
}

/* =========================================
   Responder Task
   ========================================= */
static void responder_task(void *arg)
{
    telemetry_t evt;
    int64_t last_tx_time = 0;

    while (1)
    {
        // Wait for notification from ISR
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);

        int64_t drain_start = esp_timer_get_time();
        int64_t cb_start_time = 0;
        int64_t check_pass_time = 0;

        // Drain queue, keep only latest
        while (xQueueReceive(responder_queue, &evt, 0))
        {
            measured_rssi = evt.last_rssi;
            last_trigger_seq = evt.seq;
            cb_start_time = evt.callback_start_time;
            check_pass_time = evt.check_pass_time;
            if (evt.bob_delay_us != g_current_bob_delay_us) {
                g_current_bob_delay_us = evt.bob_delay_us;
            }
            // taskYIELD();
        }
        int64_t drain_end = esp_timer_get_time();

        // Capture timestamp inside task
        int64_t trigger_rx_time = esp_timer_get_time();

        // Wait exactly target us from reception
        int64_t target_us = trigger_rx_time + g_current_bob_delay_us;
        while (esp_timer_get_time() < target_us)
        {
            // busy wait for precise timing
        }

        // Build and transmit beacon
        build_beacon();
        esp_wifi_80211_tx(WIFI_IF_STA, beacon_frame, beacon_len, false);

        int64_t current_tx_time = esp_timer_get_time();

        // Send timing info to queue
        timing_msg_t t_msg = {
            .callback_duration = check_pass_time - cb_start_time,
            .handover_duration = drain_start - check_pass_time,
            .drain_duration = drain_end - drain_start,
            .interval_duration = (last_tx_time == 0) ? 0 : (current_tx_time - last_tx_time)};
        if (timing_queue_enabled)
        {
            xQueueSend(timing_queue, &t_msg, 0);
        }

        last_tx_time = current_tx_time;

        // ESP_LOGI(TAG, "Received Seq = %d, rssi = %d ",
        //          last_trigger_seq, measured_rssi);
        printf("Seq:%d\n", last_trigger_seq);
    }
}

/* =========================================
   Wi-Fi Init
   ========================================= */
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
    wifi_promiscuous_filter_t filter = {
        .filter_mask = WIFI_PROMIS_FILTER_MASK_MGMT};
    esp_wifi_set_promiscuous_filter(&filter);
    esp_wifi_set_promiscuous_rx_cb(wifi_sniffer_cb);
    esp_wifi_set_promiscuous(true);
}

/* =========================================
   Main
   ========================================= */
void app_main(void)
{
    nvs_flash_init();

    ESP_ERROR_CHECK(esp_netif_init());                // REQUIRED
    ESP_ERROR_CHECK(esp_event_loop_create_default()); // REQUIRED
    wifi_init();
    responder_queue = xQueueCreate(RESPONDER_QUEUE_LEN, sizeof(telemetry_t));

    if (timing_queue_enabled)
    {
        timing_queue = xQueueCreate(10, sizeof(timing_msg_t));
        xTaskCreate(timing_task,
                    "Timing Task",
                    2048,
                    NULL,
                    2,
                    NULL);
    }

    xTaskCreate(responder_task,
                "RSSI Responder",
                4096,
                NULL,
                2,
                &responder_task_handle);

    while (true)
    {
        vTaskDelay(portMAX_DELAY);
    }
}
