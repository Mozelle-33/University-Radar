#ifndef RADAR_USB_DEBUG_H
#define RADAR_USB_DEBUG_H

#include "radar_core.h"

#define USB_BENCH_ADV_LENGTH (RADAR_ADV_LENGTH + 4)

typedef struct {
  char json[512];
  size_t length;
  bool overflow;
} usb_command_t;

typedef struct {
  radar_config_t config;
  radar_dwell_t dwell;
  radar_store_t records;
  uint8_t token[8], expected_peer[8];
  uint32_t epoch, received, led_triggers, buzzer_triggers;
  int64_t started, deadline;
  int8_t last_rssi;
  bool running, radio_fault;
} usb_bench_t;

bool usb_debug_open(void);
bool usb_debug_receive(usb_command_t *command);
void usb_debug_reply(int32_t id, const char *json);

const char *usb_bench_start(usb_bench_t *bench, int32_t epoch, int32_t seconds, int32_t tags,
                            const char *token, const char *peer);
bool usb_bench_stop(usb_bench_t *bench, const char *token);
void usb_bench_encode(const usb_bench_t *bench, uint8_t payload[USB_BENCH_ADV_LENGTH]);
bool usb_bench_decode(const uint8_t *data, size_t length, radar_peer_t *peer);
bool usb_bench_sighting(usb_bench_t *bench, const radar_peer_t *peer, int8_t rssi, int64_t seen);

#endif
