/* University Radar: nRF52832-QFAA, Zephyr Bluetooth controller and host.
 * The three status LEDs follow both the original and card schematics.
 * This application is flashed from address 0 via SWD, without SoftDevice/bootloader.
 */
#include <zephyr.h>
#include <device.h>
#include <drivers/gpio.h>
#include <drivers/adc.h>
#include <bluetooth/bluetooth.h>
#include <bluetooth/conn.h>
#include <bluetooth/gatt.h>
#include <bluetooth/hci.h>
#include <settings/settings.h>
#include <sys/byteorder.h>
#include <data/json.h>
#include <sys/atomic.h>
#include <random/rand32.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <time.h>
#include <errno.h>
#include <stdarg.h>
#include "radar_core.h"
#include "radar_device.h"
#include "wire.h"
#ifdef RADAR_USB_DEBUG
#include "radar_buzzer.h"
#include "usb_debug.h"
#endif

#define LED_RED 25
#define LED_GREEN 26
#define LED_BLUE 27
#ifdef RADAR_USB_DEBUG
#define FIRMWARE_VERSION "0.1.7-zephyr-usb"
BUILD_ASSERT(CONFIG_BT_MAX_PAIRED == 2 && !IS_ENABLED(CONFIG_BT_KEYS_OVERWRITE_OLDEST),
             "Preserve the original bond when enrolling a second client");
#else
#define FIRMWARE_VERSION "0.1.3-zephyr"
#endif
#define PAIRING_WINDOW_MS 60000
#define TOKEN_ROTATION_MS (15u * 60u * 1000u)
#define RADIO_RETRY_MS 750
BUILD_ASSERT(sizeof(radar_config_t) == 16, "Keep the v1 config layout in NVS");
BUILD_ASSERT(sizeof(radar_store_t) == 1292, "Keep the v1 record layout in NVS");
static struct bt_uuid_128 service_uuid = BT_UUID_INIT_128(RADAR_SERVICE_UUID_BYTES);
static struct bt_uuid_128 write_uuid = BT_UUID_INIT_128(RADAR_WRITE_UUID_BYTES);
static struct bt_uuid_128 notify_uuid = BT_UUID_INIT_128(RADAR_NOTIFY_UUID_BYTES);
static const struct device *gpio;
static const struct device *adc;
static radar_config_t config = { .revision = 1, .school = 1, .min_shared = 1, .require_school = 1 };
static radar_store_t store, next_store;
static radar_dwell_t dwell;
static wire_rx_t rx;
static uint8_t token[8], adv_payload[RADAR_ADV_LENGTH];
/* Maintenance identity is independent of Flash settings and rotating peer tokens. */
static char device_serial[RADAR_SERIAL_SIZE], setup_name[9];
static uint32_t epoch_base;
static int64_t epoch_uptime, token_uptime, pairing_deadline;
static bool advertising, scanning, settings_ready, flash_fault, radio_fault, radio_initialized, commissioning;
static atomic_t radio_dirty = ATOMIC_INIT(1);
static atomic_t match_led_on;
static struct bt_conn *connection;
static uint32_t connection_session;
K_MUTEX_DEFINE(connection_lock);
typedef struct { uint32_t session; uint8_t length; uint8_t data[20]; } rx_frame_t;
typedef struct {
  radar_peer_t peer;
  int64_t seen;
#ifdef RADAR_USB_DEBUG
  int8_t rssi;
  bool test;
#endif
} sighting_t;
K_MSGQ_DEFINE(rx_queue, sizeof(rx_frame_t), 24, 4);
K_MSGQ_DEFINE(peer_queue, sizeof(sighting_t), 8, 4);
static char response[WIRE_MAX + 1];
static size_t response_length;
static radar_record_t page[8];
#ifdef RADAR_USB_DEBUG
static usb_bench_t usb_bench = { .last_rssi = -127 };
static uint8_t test_adv_payload[USB_BENCH_ADV_LENGTH];
static bool usb_ready, green_ready;
static bool cue_active;
static uint32_t cue_started, next_tone_ms, saved_cues, nearby_reports;
#endif

static uint32_t epoch_now(void) { return epoch_base ? epoch_base + (uint32_t)((k_uptime_get() - epoch_uptime) / 1000) : 0; }
static void led(unsigned int pin, bool on) { if (gpio) gpio_pin_set(gpio, pin, !on); }

#if DT_NODE_HAS_STATUS(DT_NODELABEL(cob_enable), okay)
static const struct gpio_dt_spec cob_output = GPIO_DT_SPEC_GET(DT_NODELABEL(cob_enable), gpios);
static bool cob_ready;
static int64_t cob_next_pulse;
#endif

static void stop_match_feedback(struct k_timer *timer) {
  ARG_UNUSED(timer);
  led(LED_GREEN, false);
#if DT_NODE_HAS_STATUS(DT_NODELABEL(cob_enable), okay)
  if (cob_ready) gpio_pin_set_dt(&cob_output, 0);
#endif
  atomic_clear(&match_led_on);
}
K_TIMER_DEFINE(match_timer, stop_match_feedback, NULL);

static bool match_feedback(void) {
  unsigned int key = irq_lock();
  bool triggered = atomic_cas(&match_led_on, 0, 1);
  if (triggered) {
    led(LED_GREEN, true);
#if DT_NODE_HAS_STATUS(DT_NODELABEL(cob_enable), okay)
    int64_t now = k_uptime_get();
    if (cob_ready && now >= cob_next_pulse && !gpio_pin_set_dt(&cob_output, 1)) {
      cob_next_pulse = now + 1000;
    }
#endif
    /* The timer turns off the on-chip GPIOs while BLE can keep sending. */
    k_timer_start(&match_timer, K_MSEC(RADAR_MATCH_LED_MS), K_NO_WAIT);
  }
  irq_unlock(key);
#ifdef RADAR_USB_DEBUG
  if (triggered && radar_buzzer_config()->on_match && radar_buzzer_start() && usb_bench.running) {
    usb_bench.buzzer_triggers++;
  }
#endif
  return triggered;
}

#ifdef RADAR_USB_DEBUG
/* The longer cue is reserved for a real encounter committed to NVS. The
 * separate RAM-only radio test retains its original single short pulse. */
static void poll_saved_cue(void) {
  if (!cue_active) return;
  uint32_t elapsed = k_uptime_get_32() - cue_started;
  radar_cue_t cue = radar_saved_cue(elapsed);
  led(LED_BLUE, cue == RADAR_CUE_BLUE);
  led(LED_GREEN, cue == RADAR_CUE_GREEN);
  const struct radar_buzzer_config *sound = radar_buzzer_config();
  if (sound->on_match && radar_cue_tone_due(elapsed, sound->duration_ms, &next_tone_ms)) {
    radar_buzzer_start();
  }
  cue_active = cue != RADAR_CUE_FINISHED;
}
static void start_saved_cue(void) {
  /* A second peer may be stored during a cue. Keep the existing sequence
   * bounded to ten seconds rather than continually restarting the buzzer. */
  if (cue_active) return;
  cue_started = k_uptime_get_32();
  cue_active = true;
  saved_cues++;
  next_tone_ms = radar_buzzer_config()->on_match ? 0 : RADAR_FEEDBACK_END_MS;
  poll_saved_cue();
}
#endif

static void error_reply(const char *message) { snprintf(response, sizeof(response), "{\"ok\":false,\"error\":\"%s\"}", message); response_length = strlen(response); }
static bool append(const char *format, ...) {
  va_list args; va_start(args, format);
  int count = vsnprintf(response + response_length, sizeof(response) - response_length, format, args); va_end(args);
  if (count < 0 || (size_t)count >= sizeof(response) - response_length) { error_reply("response_too_large"); return false; }
  response_length += count; return true;
}
static int radar_settings_set(const char *key, size_t length, settings_read_cb read, void *arg) {
  if (!strcmp(key, "config")) {
    radar_config_t candidate;
    if (length == sizeof(candidate) && read(arg, &candidate, sizeof(candidate)) == sizeof(candidate)
        && radar_config_valid(&candidate)) config = candidate;
    else flash_fault = true;
    return 0;
  }
  if (!strcmp(key, "store")) {
    if (length == sizeof(next_store) && read(arg, &next_store, sizeof(next_store)) == sizeof(next_store)
        && radar_store_valid(&next_store)) store = next_store;
    else flash_fault = true;
    return 0;
  }
  return -ENOENT;
}
SETTINGS_STATIC_HANDLER_DEFINE(radar, "radar", NULL, radar_settings_set, NULL, NULL);

typedef struct {
  bt_addr_le_t addresses[CONFIG_BT_MAX_PAIRED];
  uint8_t count;
} paired_clients_t;
static void remember_bond(const struct bt_bond_info *info, void *user) {
  paired_clients_t *clients = user;
  if (clients->count < ARRAY_SIZE(clients->addresses)) {
    bt_addr_le_copy(&clients->addresses[clients->count], &info->addr);
    clients->count++;
  }
}
static paired_clients_t read_bonds(void) {
  paired_clients_t clients = {0};
  bt_foreach_bond(BT_ID_DEFAULT, remember_bond, &clients);
  return clients;
}
static bool pairing_window_open(void) {
  return k_uptime_get() < pairing_deadline;
}
#ifdef RADAR_USB_DEBUG
static void pairing_expired(struct k_timer *timer) {
  ARG_UNUSED(timer);
  atomic_set(&radio_dirty, 1);
}
K_TIMER_DEFINE(wired_pairing, pairing_expired, NULL);
static void pairing_complete(struct bt_conn *conn, bool bonded) {
  ARG_UNUSED(conn);
  if (bonded) k_timer_stop(&wired_pairing);
  atomic_set(&radio_dirty, 1);
}
#endif
static bool can_enroll(uint8_t count) {
  bool wired = false;
#ifdef RADAR_USB_DEBUG
  wired = k_timer_remaining_get(&wired_pairing) > 0;
#endif
  return radar_new_bond_allowed(count, CONFIG_BT_MAX_PAIRED, pairing_window_open(), wired);
}
static bool allow_phone(const struct bt_conn *conn) {
  paired_clients_t clients = read_bonds();
  bool known = false;
  for (uint8_t i = 0; i < clients.count; ++i) {
    if (!bt_addr_le_cmp(bt_conn_get_dst(conn), &clients.addresses[i])) known = true;
  }
  return radar_connection_allowed(settings_ready, known, can_enroll(clients.count));
}
static enum bt_security_err pairing_accept(struct bt_conn *conn,
                                          const struct bt_conn_pairing_feat *features) {
  ARG_UNUSED(features);
  return allow_phone(conn) ? BT_SECURITY_ERR_SUCCESS : BT_SECURITY_ERR_PAIR_NOT_ALLOWED;
}
static const struct bt_conn_auth_cb auth_callbacks = {
  .pairing_accept = pairing_accept,
#ifdef RADAR_USB_DEBUG
  .pairing_complete = pairing_complete,
#endif
};
static struct bt_conn *get_connection(uint32_t session) {
  struct bt_conn *result;
  k_mutex_lock(&connection_lock, K_FOREVER);
  result = connection && (!session || session == connection_session) ? bt_conn_ref(connection) : NULL;
  k_mutex_unlock(&connection_lock);
  return result;
}
static void connected(struct bt_conn *conn, uint8_t error) {
  if (error) { atomic_set(&radio_dirty, 1); return; }
  if (!allow_phone(conn)) {
    atomic_set(&radio_dirty, 1);
    bt_conn_disconnect(conn, BT_HCI_ERR_REMOTE_USER_TERM_CONN);
    return;
  }
  k_mutex_lock(&connection_lock, K_FOREVER);
  if (connection) bt_conn_unref(connection);
  connection = bt_conn_ref(conn);
  if (++connection_session == 0) connection_session++;
  k_mutex_unlock(&connection_lock);
  atomic_set(&radio_dirty, 1);
  /* Encrypted transport with Just Works bonding. No MITM protection without an I/O channel. */
  bt_conn_set_security(conn, BT_SECURITY_L2);
}
static void disconnected(struct bt_conn *conn, uint8_t reason) {
  ARG_UNUSED(reason);
  k_mutex_lock(&connection_lock, K_FOREVER);
  if (connection == conn) {
    bt_conn_unref(connection);
    connection = NULL;
    k_msgq_purge(&rx_queue);
  }
  k_mutex_unlock(&connection_lock);
  atomic_set(&radio_dirty, 1);
}
static struct bt_conn_cb connection_callbacks = { .connected = connected, .disconnected = disconnected };
static ssize_t write_frame(struct bt_conn *conn, const struct bt_gatt_attr *attr, const void *buffer, uint16_t length, uint16_t offset, uint8_t flags) {
  ARG_UNUSED(attr); ARG_UNUSED(flags);
  if (offset || length < 7 || length > 20 || bt_conn_get_security(conn) < BT_SECURITY_L2) return BT_GATT_ERR(BT_ATT_ERR_WRITE_NOT_PERMITTED);
  k_mutex_lock(&connection_lock, K_FOREVER);
  uint32_t session = connection == conn ? connection_session : 0;
  k_mutex_unlock(&connection_lock);
  if (!session) return BT_GATT_ERR(BT_ATT_ERR_WRITE_NOT_PERMITTED);
  rx_frame_t frame = { .session = session, .length = length };
  memcpy(frame.data, buffer, length);
  if (k_msgq_put(&rx_queue, &frame, K_NO_WAIT)) return BT_GATT_ERR(BT_ATT_ERR_INSUFFICIENT_RESOURCES);
  return length;
}
BT_GATT_SERVICE_DEFINE(radar_service,
  BT_GATT_PRIMARY_SERVICE(&service_uuid),
  BT_GATT_CHARACTERISTIC(&write_uuid.uuid, BT_GATT_CHRC_WRITE, BT_GATT_PERM_WRITE_ENCRYPT, NULL, write_frame, NULL),
  BT_GATT_CHARACTERISTIC(&notify_uuid.uuid, BT_GATT_CHRC_NOTIFY, BT_GATT_PERM_NONE, NULL, NULL, NULL),
  BT_GATT_CCC(NULL, BT_GATT_PERM_READ_ENCRYPT | BT_GATT_PERM_WRITE_ENCRYPT)
);
static int send_response(struct bt_conn *conn, uint16_t id) {
  const struct bt_gatt_attr *notify = &radar_service.attrs[4];
  if (bt_conn_get_security(conn) < BT_SECURITY_L2
      || !bt_gatt_is_subscribed(conn, notify, BT_GATT_CCC_NOTIFY)) return -ENOTCONN;
  size_t count = (response_length + WIRE_PAYLOAD - 1) / WIRE_PAYLOAD;
  int result = 0;
  for (uint8_t index = 0; index < count; index++) {
    uint8_t frame[20]; size_t length = wire_encode_frame(id, response, response_length, index, frame);
    for (unsigned int retry = 0; retry < 60; retry++) {
      result = bt_gatt_notify(conn, notify, frame, length);
      if (result != -ENOMEM && result != -EAGAIN) break;
#ifdef RADAR_USB_DEBUG
      poll_saved_cue();
#endif
      k_sleep(K_MSEC(10));
    }
    if (result) break;
  }
  return result;
}
static uint8_t battery_percent(void) {
  static uint8_t last = 0;
  static int64_t sampled_at = -60000;
  if (!adc || k_uptime_get() - sampled_at < 60000) return last;
  int16_t raw;
  struct adc_sequence sequence = { .channels = BIT(0), .buffer = &raw, .buffer_size = sizeof(raw), .resolution = 12 };
  if (!adc_read(adc, &sequence)) {
    int32_t millivolts = raw; adc_raw_to_millivolts(600, ADC_GAIN_1_6, 12, &millivolts);
    millivolts *= 2; /* R8 = R9 = 1 Mohm, AIN2 sees half of VBAT. */
    last = millivolts <= 3300 ? 0 : millivolts >= 4200 ? 100 : (millivolts - 3300) * 100 / 900;
    sampled_at = k_uptime_get();
  }
  return last;
}
/* One-byte signed fields allow -1 as the missing-boolean sentinel; the JSON parser
 * writes the boolean representation (0 or 1) into that byte. */
struct json_config { int8_t discovery; char *mode; int32_t schoolId; int32_t tags[12]; size_t tags_count; int32_t minSharedTags; int8_t requireSameSchool; int32_t intentExpiresAt; int32_t time; };
static const struct json_obj_descr config_description[] = {
  JSON_OBJ_DESCR_PRIM(struct json_config, discovery, JSON_TOK_TRUE),
  JSON_OBJ_DESCR_PRIM(struct json_config, mode, JSON_TOK_STRING),
  JSON_OBJ_DESCR_PRIM(struct json_config, schoolId, JSON_TOK_NUMBER),
  JSON_OBJ_DESCR_ARRAY(struct json_config, tags, 12, tags_count, JSON_TOK_NUMBER),
  JSON_OBJ_DESCR_PRIM(struct json_config, minSharedTags, JSON_TOK_NUMBER),
  JSON_OBJ_DESCR_PRIM(struct json_config, requireSameSchool, JSON_TOK_TRUE),
  JSON_OBJ_DESCR_PRIM(struct json_config, intentExpiresAt, JSON_TOK_NUMBER),
  JSON_OBJ_DESCR_PRIM(struct json_config, time, JSON_TOK_NUMBER),
};
struct json_request {
  char *cmd;
  int32_t protocolVersion, dictionaryVersion, revision;
  struct json_config config;
  char *cursor;
  int32_t limit;
#ifdef RADAR_USB_DEBUG
  int32_t id, epoch, seconds, tags;
  int32_t frequencyHz, durationMs, dutyPermille;
  int8_t enabled, onMatch;
  char *token, *peer, *confirmSerial;
#endif
};
static const struct json_obj_descr request_description[] = {
  JSON_OBJ_DESCR_PRIM(struct json_request, cmd, JSON_TOK_STRING),
  JSON_OBJ_DESCR_PRIM(struct json_request, protocolVersion, JSON_TOK_NUMBER),
  JSON_OBJ_DESCR_PRIM(struct json_request, dictionaryVersion, JSON_TOK_NUMBER),
  JSON_OBJ_DESCR_PRIM(struct json_request, revision, JSON_TOK_NUMBER),
  JSON_OBJ_DESCR_OBJECT(struct json_request, config, config_description),
  JSON_OBJ_DESCR_PRIM(struct json_request, cursor, JSON_TOK_STRING),
  JSON_OBJ_DESCR_PRIM(struct json_request, limit, JSON_TOK_NUMBER),
#ifdef RADAR_USB_DEBUG
  JSON_OBJ_DESCR_PRIM(struct json_request, id, JSON_TOK_NUMBER),
  JSON_OBJ_DESCR_PRIM(struct json_request, epoch, JSON_TOK_NUMBER),
  JSON_OBJ_DESCR_PRIM(struct json_request, seconds, JSON_TOK_NUMBER),
  JSON_OBJ_DESCR_PRIM(struct json_request, tags, JSON_TOK_NUMBER),
  JSON_OBJ_DESCR_PRIM(struct json_request, enabled, JSON_TOK_TRUE),
  JSON_OBJ_DESCR_PRIM(struct json_request, token, JSON_TOK_STRING),
  JSON_OBJ_DESCR_PRIM(struct json_request, peer, JSON_TOK_STRING),
  JSON_OBJ_DESCR_PRIM(struct json_request, frequencyHz, JSON_TOK_NUMBER),
  JSON_OBJ_DESCR_PRIM(struct json_request, durationMs, JSON_TOK_NUMBER),
  JSON_OBJ_DESCR_PRIM(struct json_request, dutyPermille, JSON_TOK_NUMBER),
  JSON_OBJ_DESCR_PRIM(struct json_request, onMatch, JSON_TOK_TRUE),
  JSON_OBJ_DESCR_PRIM(struct json_request, confirmSerial, JSON_TOK_STRING),
#endif
};
static bool config_request(struct json_request *request, radar_config_t *candidate) {
  struct json_config *c = &request->config;
  if (request->protocolVersion != 1 || request->dictionaryVersion != RADAR_DICTIONARY_VERSION || request->revision <= 0 || !c->mode
    || c->discovery < 0 || c->discovery > 1 || c->requireSameSchool < 0 || c->requireSameSchool > 1 || c->tags_count > 12 || c->intentExpiresAt < 0
    || (strcmp(c->mode, "student") && strcmp(c->mode, "alumni")) || c->schoolId < 1 || c->schoolId > 3 || c->minSharedTags < 1 || c->minSharedTags > 3
    || c->time < 1700000000 || c->time > 2100000000 || (c->discovery && (c->intentExpiresAt <= c->time || c->intentExpiresAt - c->time > 8 * 86400))) return false;
  memset(candidate, 0, sizeof(*candidate)); candidate->revision = request->revision;
  candidate->expires_at = c->intentExpiresAt; candidate->mode = !strcmp(c->mode, "alumni");
  candidate->school = c->schoolId; candidate->min_shared = c->minSharedTags; candidate->require_school = c->requireSameSchool; candidate->discovery = c->discovery;
  for (size_t i = 0; i < c->tags_count; i++) {
    if (c->tags[i] < 1 || c->tags[i] > 12) return false;
    uint16_t bit = BIT(c->tags[i] - 1); if (candidate->tags & bit) return false; candidate->tags |= bit;
  }
  return radar_config_valid(candidate) && (!candidate->discovery || candidate->tags);
}
static bool append_tags(uint16_t tags) {
  if (!append("[")) return false;
  bool first = true;
  for (uint8_t id = 1; id <= 12; id++) {
    if (tags & BIT(id - 1)) {
      if (!append("%s%u", first ? "" : ",", id)) return false;
      first = false;
    }
  }
  return append("]");
}
static void records_response(const struct json_request *request) {
  if (!request->cursor || strlen(request->cursor) > 10 || request->limit < 1 || request->limit > 8) { error_reply("invalid_pagination"); return; }
  for (const char *p = request->cursor; *p; p++) if (*p < '0' || *p > '9') { error_reply("invalid_cursor"); return; }
  unsigned long parsed = strtoul(request->cursor, NULL, 10);
  if (parsed >= store.next_sequence && parsed != 0) { error_reply("cursor_out_of_range_reconnect_and_sync_from_start"); return; }
  uint32_t cursor = parsed;
  bool more;
  size_t count = radar_store_page(&store, cursor, page, request->limit, &more);
  response_length = 0; append("{\"ok\":true,\"records\":[");
  for (size_t i = 0; i < count; i++) {
    const radar_record_t *r = &page[i]; char peer_id[17], day[11];
    for (size_t j = 0; j < 8; j++) snprintf(peer_id + 2 * j, 3, "%02X", r->token[j]);
    time_t local = (time_t)r->timestamp + 8 * 3600;
    struct tm tm;
    if (!gmtime_r(&local, &tm) ||
        snprintf(day, sizeof(day), "%04d-%02d-%02d", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday) != 10) {
      error_reply("invalid_record_date"); return;
    }
    const char *period = tm.tm_hour < 12 ? "上午" : tm.tm_hour < 18 ? "下午" : "晚间";
    if (!append("%s{\"id\":\"%lu\",\"peerId\":\"%s\",\"mode\":\"%s\",\"schoolId\":%u,\"tags\":", i ? "," : "", (unsigned long)r->sequence, peer_id, r->mode ? "alumni" : "student", r->school)
        || !append_tags(r->tags)
        || !append(",\"day\":\"%s\",\"period\":\"%s\",\"context\":\"离线相遇\"}", day, period)) return;
    cursor = r->sequence;
  }
  append("],\"nextCursor\":\"%lu\",\"hasMore\":%s}", (unsigned long)cursor, more ? "true" : "false");
}
static void reset_sightings(void) {
  k_msgq_purge(&peer_queue);
  radar_dwell_reset(&dwell);
}
static bool bench_running(void) {
#ifdef RADAR_USB_DEBUG
  return usb_bench.running;
#else
  return false;
#endif
}
static void refresh_discovery(void) {
  reset_sightings();
  atomic_set(&radio_dirty, 1);
}
static void set_clock(uint32_t value) {
  epoch_base = value;
  epoch_uptime = k_uptime_get();
  refresh_discovery();
}
static bool save_config(const radar_config_t *candidate) {
  if (!settings_ready) { error_reply("settings_unavailable"); return false; }
  if (settings_save_one("radar/config", candidate, sizeof(*candidate))) {
    flash_fault = true;
    error_reply("flash_write_failed");
    return false;
  }
  config = *candidate;
  response_length = 0;
  append("{\"ok\":true,\"appliedRevision\":%lu}", (unsigned long)config.revision);
  return true;
}
#ifdef RADAR_USB_DEBUG
static void usb_bench_response(void) {
  char peer[17] = "";
  uint32_t timestamp = 0;
  const radar_store_t *records = &usb_bench.records;
  if (records->count) {
    const radar_record_t *record = &records->records[(records->head + RADAR_RECORD_CAPACITY - 1) % RADAR_RECORD_CAPACITY];
    bin2hex(record->token, sizeof(record->token), peer, sizeof(peer));
    timestamp = record->timestamp;
  }
  response_length = 0;
  append("{\"ok\":true,\"firmware\":\"" FIRMWARE_VERSION "\",\"serialNumber\":\"%s\","
         "\"radioReady\":%s,\"running\":%s,\"radioError\":%d,\"ledReady\":%s,"
         "\"received\":%lu,\"lastRssi\":%d,\"records\":%u,\"recordPeer\":\"%s\","
         "\"recordTime\":%lu,\"ledTriggers\":%lu,\"buzzerTriggers\":%lu,\"buzzerOnMatch\":%s}",
         device_serial, radio_initialized && settings_ready ? "true" : "false",
         usb_bench.running ? "true" : "false", radio_fault || usb_bench.radio_fault ? 1 : 0, green_ready ? "true" : "false",
         (unsigned long)usb_bench.received, usb_bench.last_rssi, records->count, peer,
         (unsigned long)timestamp, (unsigned long)usb_bench.led_triggers,
         (unsigned long)usb_bench.buzzer_triggers, radar_buzzer_config()->on_match ? "true" : "false");
}
static void usb_config_response(void) {
  response_length = 0;
  if (!append("{\"ok\":true,\"revision\":%lu,\"config\":{\"mode\":\"%s\",\"schoolId\":%u,"
              "\"discovery\":%s,\"minSharedTags\":%u,\"requireSameSchool\":%s,"
              "\"intentExpiresAt\":%lu,\"time\":%lu,\"tags\":",
              (unsigned long)config.revision, config.mode ? "alumni" : "student", config.school,
              config.discovery ? "true" : "false", config.min_shared, config.require_school ? "true" : "false",
              (unsigned long)config.expires_at, (unsigned long)epoch_now())
      || !append_tags(config.tags)) return;
  append("}}");
}
static void usb_buzzer_response(void) {
  const struct radar_buzzer_config *buzzer = radar_buzzer_config();
  struct radar_buzzer_status state = radar_buzzer_status();
  response_length = 0;
  append("{\"ok\":true,\"frequencyHz\":%lu,\"durationMs\":%lu,\"dutyPermille\":%lu,"
         "\"onMatch\":%s,\"active\":%s}",
         (unsigned long)buzzer->frequency_hz, (unsigned long)buzzer->duration_ms,
         (unsigned long)buzzer->duty_permille, buzzer->on_match ? "true" : "false",
         state.active ? "true" : "false");
}
static void handle_usb_command(const struct json_request *request) {
  if (!strcmp(request->cmd, "pairingStatus") || !strcmp(request->cmd, "pairingWindow")) {
    struct bt_conn *conn = get_connection(0);
    bool connected_now = conn != NULL;
    bool encrypted = conn && bt_conn_get_security(conn) >= BT_SECURITY_L2;
    if (conn) bt_conn_unref(conn);
    uint8_t count = read_bonds().count;
    if (!strcmp(request->cmd, "pairingWindow")) {
      if (request->enabled == 1) {
        if (!radio_initialized || !settings_ready || radio_fault || flash_fault) {
          error_reply("pairing_unavailable"); return;
        }
        if (connected_now || bench_running() || config.discovery) {
          error_reply("pause_and_disconnect_first"); return;
        }
        if (count != 1) { error_reply("need_one_saved_client"); return; }
        k_timer_start(&wired_pairing, K_MSEC(PAIRING_WINDOW_MS), K_NO_WAIT);
      } else if (request->enabled == 0) {
        k_timer_stop(&wired_pairing);
      } else { error_reply("invalid_pairing_request"); return; }
      atomic_set(&radio_dirty, 1);
    }
    response_length = 0;
    append("{\"ok\":true,\"bondCount\":%u,\"connected\":%s,\"encrypted\":%s,\"extraWindowMs\":%lu}",
           count, connected_now ? "true" : "false", encrypted ? "true" : "false",
           (unsigned long)k_timer_remaining_get(&wired_pairing));
  } else if (!strcmp(request->cmd, "clearEncounters")) {
    if (!settings_ready || flash_fault) { error_reply("settings_unavailable"); return; }
    if (!request->confirmSerial || strcmp(request->confirmSerial, device_serial)) {
      error_reply("serial_mismatch"); return;
    }
    struct bt_conn *conn = get_connection(0);
    if (conn) bt_conn_unref(conn);
    if (conn || bench_running() || cue_active || scanning || radar_is_active(&config, epoch_now())) {
      error_reply("pause_and_disconnect_first"); return;
    }
    char last[11];
    snprintf(last, sizeof(last), "%lu", (unsigned long)(store.next_sequence - 1));
    if (!request->cursor || strcmp(request->cursor, last) || request->limit != store.count) {
      error_reply("history_changed"); return;
    }
    uint16_t removed = store.count;
    if (removed) {
      radar_store_init(&next_store);
      /* The phone may retain its last cursor and old record IDs. */
      next_store.next_sequence = store.next_sequence;
      if (settings_save_one("radar/store", &next_store, sizeof(next_store))) {
        flash_fault = true; error_reply("flash_write_failed"); return;
      }
      store = next_store;
      reset_sightings();
    }
    response_length = 0;
    append("{\"ok\":true,\"removed\":%u,\"encounterCount\":0}", removed);
  } else if (!strcmp(request->cmd, "getConfiguration")) {
    usb_config_response();
  } else if (!strcmp(request->cmd, "clock")) {
    if (bench_running()) { error_reply("test_busy"); return; }
    if (request->epoch < 1700000000 || request->epoch > 2100000000) { error_reply("invalid_clock"); return; }
    set_clock(request->epoch);
    response_length = 0;
    append("{\"ok\":true,\"clockReady\":true,\"time\":%lu}", (unsigned long)epoch_now());
  } else if (!strcmp(request->cmd, "discovery")) {
    if (bench_running()) { error_reply("test_busy"); return; }
    if (request->enabled < 0 || request->enabled > 1) { error_reply("invalid_discovery"); return; }
    radar_config_t candidate = config;
    candidate.discovery = request->enabled;
    if (candidate.discovery && !radar_is_active(&candidate, epoch_now())) {
      error_reply("discovery_needs_valid_configuration_and_clock");
      return;
    }
    if (candidate.discovery != config.discovery && candidate.revision < INT32_MAX) candidate.revision++;
    if (save_config(&candidate)) refresh_discovery();
  } else if (!strcmp(request->cmd, "getBuzzer")) {
    usb_buzzer_response();
  } else if (!strcmp(request->cmd, "configureBuzzer")) {
    if (bench_running()) { error_reply("test_busy"); return; }
    if (!settings_ready) { error_reply("settings_unavailable"); return; }
    const struct radar_buzzer_config candidate = {
      .frequency_hz = request->frequencyHz, .duration_ms = request->durationMs,
      .duty_permille = request->dutyPermille, .on_match = request->onMatch,
    };
    int result = radar_buzzer_configure(&candidate);
    if (!result) usb_buzzer_response();
    else if (result == -EINVAL) error_reply("invalid_buzzer_configuration");
    else if (result == -EBUSY) error_reply("buzzer_busy");
    else { flash_fault = true; error_reply("flash_write_failed"); }
  } else if (!strcmp(request->cmd, "buzzer")) {
    if (!radar_buzzer_status().ready) { error_reply("buzzer_unavailable"); return; }
    if (bench_running() || !radar_buzzer_start()) { error_reply("buzzer_busy"); return; }
    usb_buzzer_response();
  } else if (!strcmp(request->cmd, "stopBuzzer")) {
    next_tone_ms = RADAR_FEEDBACK_END_MS;
    radar_buzzer_stop();
    usb_buzzer_response();
  } else if (!strcmp(request->cmd, "diagnostics")) {
    struct radar_buzzer_status buzzer = radar_buzzer_status();
    response_length = 0;
    append("{\"ok\":true,\"scanning\":%s,\"advertising\":%s,\"settingsReady\":%s,"
           "\"radioFault\":%s,\"flashFault\":%s,\"testRunning\":%s,\"encounterCount\":%u,"
           "\"nearbyReports\":%lu,\"savedCues\":%lu,\"cueActive\":%s,"
           "\"buzzerReady\":%s,\"buzzerActive\":%s,\"buzzerFault\":%s,\"buzzerCompleted\":%lu}",
           scanning ? "true" : "false", advertising ? "true" : "false", settings_ready ? "true" : "false",
           radio_fault ? "true" : "false", flash_fault ? "true" : "false",
           bench_running() ? "true" : "false", store.count,
           (unsigned long)nearby_reports, (unsigned long)saved_cues, cue_active ? "true" : "false",
           buzzer.ready ? "true" : "false",
           buzzer.active ? "true" : "false", buzzer.fault ? "true" : "false",
           (unsigned long)buzzer.completed);
  } else if (!strcmp(request->cmd, "benchStatus")) {
    usb_bench_response();
  } else if (!strcmp(request->cmd, "start")) {
    if (cue_active) { error_reply("feedback_busy"); return; }
    if (k_timer_remaining_get(&wired_pairing)) { error_reply("pairing_busy"); return; }
    if (!settings_ready || !radio_initialized || !green_ready) { error_reply("hardware_unavailable"); return; }
    const char *error = usb_bench_start(&usb_bench, request->epoch, request->seconds,
                                       request->tags, request->token, request->peer);
    if (error) { error_reply(error); return; }
    refresh_discovery();
    usb_bench_response();
  } else if (!strcmp(request->cmd, "stop")) {
    if (!usb_bench_stop(&usb_bench, request->token)) { error_reply("wrong_test"); return; }
    refresh_discovery();
    usb_bench_response();
  } else {
    error_reply("unknown_command");
  }
}
#endif
static int32_t handle_request(char *body, size_t length, bool via_usb) {
  struct json_request request = { .config = { .discovery = -1, .requireSameSchool = -1, .tags_count = 13, .intentExpiresAt = -1 } };
  int32_t id = 0;
#ifdef RADAR_USB_DEBUG
  request.enabled = request.onMatch = -1;
#endif
  int64_t found = json_obj_parse(body, length, request_description, ARRAY_SIZE(request_description), &request);
#ifdef RADAR_USB_DEBUG
  id = request.id;
#endif
  if (found < 0 || !(found & BIT(0)) || !request.cmd || (via_usb && id <= 0)) {
    error_reply("invalid_json");
    return id;
  }
  if (!strcmp(request.cmd, "status")) {
    if (request.protocolVersion != 1) { error_reply("protocol_mismatch"); return id; }
    response_length = 0; append("{\"ok\":true,\"protocolVersion\":1,\"dictionaryVersion\":1,\"firmware\":\"" FIRMWARE_VERSION "\",\"serialNumber\":\"%s\",\"battery\":%u,\"appliedRevision\":%lu,\"clockReady\":%s,\"flashFault\":%s,\"radioFault\":%s}", device_serial, battery_percent(), (unsigned long)config.revision, epoch_now() ? "true" : "false", flash_fault ? "true" : "false", radio_fault ? "true" : "false");
  } else if (!strcmp(request.cmd, "configure")) {
    radar_config_t candidate;
    if (bench_running()) { error_reply("test_busy"); return id; }
    if ((found & 0x1f) != 0x1f || !config_request(&request, &candidate)) { error_reply("invalid_configuration"); return id; }
    if (via_usb && candidate.revision <= config.revision) { error_reply("stale_configuration"); return id; }
    if (save_config(&candidate)) set_clock(request.config.time);
  } else if (!strcmp(request.cmd, "encounters")) records_response(&request);
#ifdef RADAR_USB_DEBUG
  else if (via_usb) handle_usb_command(&request);
#endif
  else error_reply("unknown_command");
  return id;
}

static bool parse_ad(struct bt_data *data, void *user) {
  if (data->type != BT_DATA_MANUFACTURER_DATA) return true;
  sighting_t *sighting = user;
  if (radar_decode_adv(data->data, data->data_len, &sighting->peer)) return false;
#ifdef RADAR_USB_DEBUG
  if (usb_bench_decode(data->data, data->data_len, &sighting->peer)) {
    sighting->test = true;
    return false;
  }
#endif
  return true;
}
static void scan_received(const bt_addr_le_t *addr, int8_t rssi, uint8_t type, struct net_buf_simple *data) {
  ARG_UNUSED(addr); ARG_UNUSED(type);
  if (rssi < RADAR_MIN_RSSI) return;
  sighting_t sighting = { 0 }; bt_data_parse(data, parse_ad, &sighting);
  if (!sighting.peer.tags) return;
#ifdef RADAR_USB_DEBUG
  sighting.rssi = rssi;
#endif
  sighting.seen = k_uptime_get(); k_msgq_put(&peer_queue, &sighting, K_NO_WAIT);
}
static void update_radio(void) {
  radio_fault = false;
  bool test = bench_running();
  bool active = test || (settings_ready && radar_is_active(&config, epoch_now()));
  if (scanning && !active) {
    int result = bt_le_scan_stop();
    if (!result || result == -EALREADY) scanning = false;
    else radio_fault = true;
  }
  if (active && !scanning) {
    struct bt_le_scan_param scan = { .type = BT_LE_SCAN_TYPE_PASSIVE, .options = BT_LE_SCAN_OPT_NONE, .interval = RADAR_SCAN_INTERVAL, .window = RADAR_SCAN_WINDOW };
    if (!bt_le_scan_start(&scan, scan_received)) scanning = true;
    else radio_fault = true;
  }
  /* Keep a non-connectable matching advertisement while the one GATT link is in use. */
  struct bt_conn *conn = get_connection(0); bool connected_now = conn != NULL;
  if (conn) bt_conn_unref(conn);
  if (advertising) {
    if (bt_le_adv_stop()) { radio_fault = true; return; }
    advertising = false;
  }
  radar_encode_adv(&config, token, adv_payload);
  struct bt_data advertising_data[2] = { BT_DATA_BYTES(BT_DATA_FLAGS, BT_LE_AD_GENERAL | BT_LE_AD_NO_BREDR), BT_DATA(BT_DATA_MANUFACTURER_DATA, adv_payload, sizeof(adv_payload)) };
#ifdef RADAR_USB_DEBUG
  if (test) {
    usb_bench_encode(&usb_bench, test_adv_payload);
    advertising_data[1] = (struct bt_data)BT_DATA(BT_DATA_MANUFACTURER_DATA, test_adv_payload, sizeof(test_adv_payload));
  }
#endif
  const struct bt_data scan_response[] = { BT_DATA(BT_DATA_UUID128_ALL, service_uuid.val, sizeof(service_uuid.val)), BT_DATA(BT_DATA_NAME_COMPLETE, CONFIG_BT_DEVICE_NAME, sizeof(CONFIG_BT_DEVICE_NAME) - 1) };
  /* Setup name is UR + six serial digits: Flags + UUID + name fit 31 bytes.
   * Active matching keeps the generic name and rotating peer token; never add
   * the stable serial suffix to active advertisements or scan responses. */
  BUILD_ASSERT((1 + 2) + (sizeof(service_uuid.val) + 2) + (sizeof(setup_name) - 1 + 2) <= 31,
               "The setup advertisement must fit a legacy 31-byte payload");
  BUILD_ASSERT((sizeof(service_uuid.val) + 2) + (sizeof(CONFIG_BT_DEVICE_NAME) - 1 + 2) <= 31,
               "The active scan response must fit a legacy 31-byte payload");
  const struct bt_data setup_advertising[] = {
    BT_DATA_BYTES(BT_DATA_FLAGS, BT_LE_AD_GENERAL | BT_LE_AD_NO_BREDR),
    BT_DATA(BT_DATA_UUID128_ALL, service_uuid.val, sizeof(service_uuid.val)),
    BT_DATA(BT_DATA_NAME_COMPLETE, setup_name, sizeof(setup_name) - 1),
  };
  paired_clients_t clients = read_bonds();
  commissioning = !test && settings_ready && can_enroll(clients.count) && !connected_now;
  uint32_t options = BT_LE_ADV_OPT_SCANNABLE;
  if (commissioning) {
    options |= BT_LE_ADV_OPT_CONNECTABLE | BT_LE_ADV_OPT_ONE_TIME;
  } else if (!test && settings_ready && !connected_now && clients.count) {
    if (bt_le_filter_accept_list_clear()) { radio_fault = true; return; }
    for (uint8_t i = 0; i < clients.count; ++i) {
      if (bt_le_filter_accept_list_add(&clients.addresses[i])) { radio_fault = true; return; }
    }
    options |= BT_LE_ADV_OPT_CONNECTABLE | BT_LE_ADV_OPT_ONE_TIME | BT_LE_ADV_OPT_FILTER_CONN;
  }
  struct bt_le_adv_param params = { .id = BT_ID_DEFAULT, .sid = 0, .secondary_max_skip = 0, .options = options, .interval_min = RADAR_ADV_INTERVAL_MIN, .interval_max = RADAR_ADV_INTERVAL_MAX, .peer = NULL };
  int result = bt_le_adv_start(&params, active ? advertising_data : setup_advertising,
                               active ? ARRAY_SIZE(advertising_data) : ARRAY_SIZE(setup_advertising),
                               active && !test ? scan_response : NULL, active && !test ? ARRAY_SIZE(scan_response) : 0);
  if (!result) advertising = true;
  else radio_fault = true;
}
static void process_sighting(const sighting_t *s) {
  if (!settings_ready || k_uptime_get() - s->seen > RADAR_DWELL_WINDOW_MS) return;
#ifdef RADAR_USB_DEBUG
  if (usb_bench.running || s->test) {
    if (s->test && usb_bench_sighting(&usb_bench, &s->peer, s->rssi, s->seen)
        && match_feedback()) usb_bench.led_triggers++;
    return;
  }
#endif
  uint32_t now = epoch_now();
  if (!memcmp(s->peer.token, token, sizeof(token))) return;
#ifdef RADAR_USB_DEBUG
  nearby_reports++;
#endif
  if (!radar_dwell_ready(&dwell, &s->peer, s->seen, radar_matches(&config, &s->peer, now))) return;
  next_store = store;
  if (!radar_store_add(&next_store, &s->peer, now)) return;
  if (settings_save_one("radar/store", &next_store, sizeof(next_store))) { flash_fault = true; return; }
  store = next_store;
#ifdef RADAR_USB_DEBUG
  start_saved_cue();
#else
  match_feedback();
#endif
}
void main(void) {
  gpio = device_get_binding(DT_LABEL(DT_NODELABEL(gpio0)));
  if (gpio) {
    gpio_pin_configure(gpio, LED_RED, GPIO_OUTPUT_HIGH);
    int green_result = gpio_pin_configure(gpio, LED_GREEN, GPIO_OUTPUT_HIGH);
    gpio_pin_configure(gpio, LED_BLUE, GPIO_OUTPUT_HIGH);
#ifdef RADAR_USB_DEBUG
    green_ready = green_result == 0;
#else
    ARG_UNUSED(green_result);
#endif
  }
#ifdef RADAR_USB_DEBUG
  radar_buzzer_init(gpio);
  usb_ready = usb_debug_open();
#endif
#if DT_NODE_HAS_STATUS(DT_NODELABEL(cob_enable), okay)
  cob_ready = device_is_ready(cob_output.port) && !gpio_pin_configure_dt(&cob_output, GPIO_OUTPUT_INACTIVE);
#endif
  adc = device_get_binding(DT_LABEL(DT_NODELABEL(adc)));
  if (adc) {
    struct adc_channel_cfg channel = { .gain = ADC_GAIN_1_6, .reference = ADC_REF_INTERNAL, .acquisition_time = ADC_ACQ_TIME(ADC_ACQ_TIME_MICROSECONDS, 40), .channel_id = 0,
#ifdef CONFIG_ADC_CONFIGURABLE_INPUTS
      .input_positive = 3, /* NRF_SAADC_INPUT_AIN2 = 3, P0.04 */
#endif
    };
    if (adc_channel_setup(adc, &channel)) adc = NULL;
  }
  radar_store_init(&store); wire_reset(&rx);
  if (!radar_read_serial(device_serial)) { led(LED_RED, true); return; }
  snprintf(setup_name, sizeof(setup_name), "UR%s", device_serial + 13);
  bt_conn_cb_register(&connection_callbacks);
  radio_initialized = !bt_conn_auth_cb_register(&auth_callbacks) && !bt_enable(NULL);
  if (!radio_initialized) {
    led(LED_RED, true);
#ifdef RADAR_USB_DEBUG
    radio_fault = true;
    if (!usb_ready) return;
#else
    return;
#endif
  }
  if (settings_subsys_init() || (radio_initialized ? settings_load() : settings_load_subtree("radar"))) flash_fault = true;
#ifdef RADAR_USB_DEBUG
  if (!radio_initialized && !flash_fault && settings_load_subtree("buzzer")) flash_fault = true;
#endif
  settings_ready = !flash_fault;
  if (settings_ready) pairing_deadline = k_uptime_get() + PAIRING_WINDOW_MS;
  /* Power loss destroys the epoch. Require time sync before resuming expiring intents. */
  sys_rand_get(token, sizeof(token)); token_uptime = k_uptime_get();
  bool was_active = false, window_closed = !pairing_window_open();
  int64_t radio_retry_at = 0;
  for (;;) {
#ifdef RADAR_USB_DEBUG
    radar_buzzer_poll();
#endif
    rx_frame_t frame;
    if (!k_msgq_get(&rx_queue, &frame, K_MSEC(20))) {
      struct bt_conn *conn = get_connection(frame.session);
      if (conn) {
        int result = wire_accept(&rx, frame.session, frame.data, frame.length, k_uptime_get_32());
        if (result == 1) {
          uint16_t id = rx.id;
          handle_request(rx.json, rx.length, false);
          send_response(conn, id);
          wire_reset(&rx);
        }
        bt_conn_unref(conn);
      }
    }
    sighting_t sighting;
    while (!k_msgq_get(&peer_queue, &sighting, K_NO_WAIT)) process_sighting(&sighting);
    int64_t now = k_uptime_get();
#ifdef RADAR_USB_DEBUG
    if (usb_bench.running && now >= usb_bench.deadline) {
      usb_bench.running = false;
      refresh_discovery();
    }
    usb_command_t command;
    if (usb_ready && usb_debug_receive(&command)) {
      int32_t id = 0;
      if (command.overflow) error_reply("command_too_long");
      else id = handle_request(command.json, command.length, true);
      usb_debug_reply(id, response);
    }
#endif
    bool active = settings_ready && radar_is_active(&config, epoch_now());
    if (was_active != active) {
      was_active = active;
      if (!active) reset_sightings();
      atomic_set(&radio_dirty, 1);
    }
    if (!window_closed && !pairing_window_open()) { window_closed = true; atomic_set(&radio_dirty, 1); }
    if (active && now - token_uptime >= TOKEN_ROTATION_MS) {
      sys_rand_get(token, sizeof(token)); token_uptime = now; atomic_set(&radio_dirty, 1);
    }
    if (radio_initialized && (atomic_cas(&radio_dirty, 1, 0) || (radio_fault && now >= radio_retry_at))) {
      update_radio();
#ifdef RADAR_USB_DEBUG
      if (usb_bench.running && radio_fault) usb_bench.radio_fault = true;
#endif
      radio_retry_at = k_uptime_get() + RADIO_RETRY_MS;
    }
#ifdef RADAR_USB_DEBUG
    if (cue_active) poll_saved_cue();
    else
#endif
    led(LED_BLUE, commissioning && (now % 4000 < 25));
    led(LED_RED, (flash_fault || radio_fault) && (now % 4000 < 25));
  }
}
