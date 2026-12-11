#include <zephyr.h>
#include <drivers/uart.h>
#include <sys/util.h>
#include <stdio.h>
#include <string.h>
#include "usb_debug.h"

K_MSGQ_DEFINE(command_queue, sizeof(usb_command_t), 4, 4);

static const struct device *const uart = DEVICE_DT_GET(DT_NODELABEL(uart0));
static const uint8_t test_suffix[] = {'U', 'R', 'T', '1'};
static usb_command_t incoming;

BUILD_ASSERT(3 + 2 + USB_BENCH_ADV_LENGTH <= 31, "Keep the test advertisement in one legacy packet");

static void accept_uart_bytes(const uint8_t *data, size_t length) {
  for (size_t i = 0; i < length; i++) {
    if (data[i] == '\n') {
      if (incoming.length || incoming.overflow) {
        k_msgq_put(&command_queue, &incoming, K_NO_WAIT);
        incoming.length = 0;
        incoming.overflow = false;
      }
    } else if (data[i] != '\r') {
      if (incoming.length == sizeof(incoming.json) - 1) incoming.overflow = true;
      else incoming.json[incoming.length++] = (char)data[i];
    }
  }
}

static void uart_receive(const struct device *device, void *user) {
  ARG_UNUSED(user);
  if (!uart_irq_update(device)) return;
  uint8_t bytes[16];
  while (uart_irq_rx_ready(device)) {
    int count = uart_fifo_read(device, bytes, sizeof(bytes));
    if (count <= 0) break;
    accept_uart_bytes(bytes, count);
  }
}

bool usb_debug_open(void) {
  if (!device_is_ready(uart)) return false;
  uart_irq_callback_user_data_set(uart, uart_receive, NULL);
  uart_irq_rx_enable(uart);
  return true;
}

bool usb_debug_receive(usb_command_t *command) {
  if (k_msgq_get(&command_queue, command, K_NO_WAIT)) return false;
  command->json[command->length] = '\0';
  return true;
}

static void write_text(const char *text) {
  for (; *text; text++) uart_poll_out(uart, (uint8_t)*text);
}

void usb_debug_reply(int32_t id, const char *json) {
  char prefix[64];
  snprintf(prefix, sizeof(prefix), "{\"id\":%ld,\"protocol\":\"radar-usb-v1\",", (long)id);
  write_text(prefix);
  write_text(json + 1);
  uart_poll_out(uart, '\n');
}

static bool read_token(const char *hex, uint8_t out[8]) {
  return hex && strlen(hex) == 16 && hex2bin(hex, 16, out, 8) == 8;
}

const char *usb_bench_start(usb_bench_t *bench, int32_t epoch, int32_t seconds, int32_t tags,
                            const char *token, const char *peer) {
  uint8_t local[8], remote[8];
  if (bench->running) return "test_busy";
  if (epoch < 1700000000 || epoch > 2100000000 || seconds < 5 || seconds > 120
      || tags < 1 || tags > RADAR_TAG_MASK
      || !read_token(token, local) || !read_token(peer, remote)
      || !memcmp(local, remote, sizeof(local))) return "invalid_test";

  memcpy(bench->token, local, sizeof(local));
  memcpy(bench->expected_peer, remote, sizeof(remote));
  bench->epoch = epoch;
  bench->config = (radar_config_t){ .revision = 1, .expires_at = epoch + seconds,
    .tags = tags, .school = 1, .min_shared = 1, .require_school = 1, .discovery = 1 };
  radar_store_init(&bench->records);
  radar_dwell_reset(&bench->dwell);
  bench->received = bench->led_triggers = bench->buzzer_triggers = 0;
  bench->radio_fault = false;
  bench->last_rssi = -127;
  bench->started = k_uptime_get();
  bench->deadline = bench->started + seconds * 1000;
  bench->running = true;
  return NULL;
}

bool usb_bench_stop(usb_bench_t *bench, const char *token) {
  uint8_t requested[8];
  if (!read_token(token, requested) || !bench->epoch || memcmp(requested, bench->token, sizeof(requested))) return false;
  bench->running = false;
  return true;
}

void usb_bench_encode(const usb_bench_t *bench, uint8_t payload[USB_BENCH_ADV_LENGTH]) {
  radar_encode_adv(&bench->config, bench->token, payload);
  memcpy(payload + RADAR_ADV_LENGTH, test_suffix, sizeof(test_suffix));
}

bool usb_bench_decode(const uint8_t *data, size_t length, radar_peer_t *peer) {
  return length == USB_BENCH_ADV_LENGTH && !memcmp(data + RADAR_ADV_LENGTH, test_suffix, sizeof(test_suffix))
    && radar_decode_adv(data, RADAR_ADV_LENGTH, peer);
}

bool usb_bench_sighting(usb_bench_t *bench, const radar_peer_t *peer, int8_t rssi, int64_t seen) {
  if (!bench->running || seen < bench->started || seen >= bench->deadline
      || memcmp(peer->token, bench->expected_peer, sizeof(bench->expected_peer))) return false;
  bench->received++;
  bench->last_rssi = rssi;
  uint32_t now = bench->epoch + (uint32_t)((seen - bench->started) / 1000);
  return radar_dwell_ready(&bench->dwell, peer, seen, radar_matches(&bench->config, peer, now))
    && radar_store_add(&bench->records, peer, now);
}
