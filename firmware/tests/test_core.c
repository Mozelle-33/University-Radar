#include "radar_core.h"
#include "wire.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static radar_store_t store;
static void test_saved_cue(void) {
  unsigned int blue = 0, green = 0, pulses = 0;
  uint32_t next = 0, tones = 0;
  radar_cue_t last = RADAR_CUE_FINISHED;
  for (uint32_t ms = 0; ms < 10000; ++ms) {
    radar_cue_t current = radar_saved_cue(ms);
    assert(current == (ms >= 5000 ? RADAR_CUE_GREEN :
           ms % 500 < 250 ? RADAR_CUE_BLUE : RADAR_CUE_DARK));
    blue += current == RADAR_CUE_BLUE;
    green += current == RADAR_CUE_GREEN;
    pulses += current == RADAR_CUE_BLUE && current != last;
    if (radar_cue_tone_due(ms, 100, &next)) {
      assert(ms == tones * 500);
      assert(!radar_cue_tone_due(ms, 100, &next));
      tones++;
    }
    last = current;
  }
  assert(pulses == 10 && blue == 2500 && green == 5000 && tones == 20);
  assert(next == 10000 && !radar_cue_tone_due(10000, 100, &next));
  assert(radar_saved_cue(10000) == RADAR_CUE_FINISHED);
  assert(radar_saved_cue(UINT32_MAX) == RADAR_CUE_FINISHED);
  next = 0;
  assert(radar_cue_tone_due(0, 100, &next));
  assert(!radar_cue_tone_due(1870, 100, &next));
  assert(next == 2000 && radar_cue_tone_due(2015, 100, &next));
  next = RADAR_FEEDBACK_END_MS;
  assert(!radar_cue_tone_due(2500, 100, &next));
  next = tones = 0;
  for (uint32_t ms = 0; ms <= 10000; ms += 20) {
    tones += radar_cue_tone_due(ms, 500, &next);
  }
  assert(tones == 10);
  puts("PASS: 5 s blinking, 5 s steady, 20 short tones, mute and missed beats");
}
static void test_phone_admission(void) {
  for (size_t capacity = 1; capacity <= 2; ++capacity) {
    assert(radar_new_bond_allowed(0, capacity, true, false));
    assert(!radar_new_bond_allowed(0, capacity, false, true));
    assert(!radar_new_bond_allowed(1, capacity, true, false));
    assert(!radar_new_bond_allowed(capacity, capacity, true, true));
  }
  assert(radar_new_bond_allowed(1, 2, false, true));
  assert(!radar_new_bond_allowed(1, 2, false, false));
  assert(!radar_new_bond_allowed(2, 2, false, true));
  assert(radar_connection_allowed(true, true, false));
  assert(radar_connection_allowed(true, false, true));
  assert(!radar_connection_allowed(true, false, false));
  assert(!radar_connection_allowed(false, true, true));
  assert(!radar_connection_allowed(false, false, true));
  puts("PASS: first bond, explicit USB enrollment, capacity limits and saved peers");
}
static void test_dwell_tracking(void) {
  radar_dwell_t dwell;
  radar_dwell_reset(&dwell);
  radar_peer_t a = { .tags = 3, .school = 1, .min_shared = 1, .token = {1} };
  radar_peer_t b = { .tags = 3, .school = 1, .min_shared = 1, .token = {2} };
  assert(!radar_dwell_ready(&dwell, &a, 1000, true));
  assert(!radar_dwell_ready(&dwell, &b, 1300, true));
  assert(!radar_dwell_ready(&dwell, &a, 2999, true));
  assert(radar_dwell_ready(&dwell, &a, 3000, true));
  assert(radar_dwell_ready(&dwell, &b, 3300, true));
  assert(!radar_dwell_ready(&dwell, &a, 3100, true));
  assert(!radar_dwell_ready(&dwell, &a, 8001, true));
  assert(!radar_dwell_ready(&dwell, &a, 8500, true));
  a.tags = 5;
  assert(!radar_dwell_ready(&dwell, &a, 10001, true));
  assert(radar_dwell_ready(&dwell, &a, 12001, true));
  assert(!radar_dwell_ready(&dwell, &a, 12200, false));
  assert(!radar_dwell_ready(&dwell, &a, 14001, true));
  radar_dwell_reset(&dwell);
  assert(!radar_dwell_ready(&dwell, &a, 16001, true));
  assert(!radar_dwell_ready(&dwell, &a, 16000, true));
  puts("PASS: concurrent peers, bounded dwell, changed rules and stale sightings");
}
int main(void) {
  test_saved_cue();
  test_phone_admission();
  test_dwell_tracking();
  radar_config_t c = { .revision = 1, .expires_at = 2000000000, .tags = 3, .mode = 0, .school = 1, .min_shared = 1, .require_school = 1, .discovery = 1 };
  radar_peer_t p = { .tags = 3, .mode = 0, .school = 1, .min_shared = 1, .require_school = 1, .token = {1,2,3,4,5,6,7,8} };
  uint32_t now = 1800000000;
  assert(radar_config_valid(&c)); assert(radar_matches(&c, &p, now));
  c.min_shared = 3; assert(!radar_matches(&c, &p, now)); c.min_shared = 1;
  p.min_shared = 3; assert(!radar_matches(&c, &p, now)); p.min_shared = 1;
  p.mode = 1; assert(!radar_matches(&c, &p, now)); c.mode = 1; assert(radar_matches(&c, &p, now));
  p.school = 2; assert(!radar_matches(&c, &p, now)); c.require_school = 0; assert(!radar_matches(&c, &p, now));
  p.require_school = 0; assert(radar_matches(&c, &p, now));
  assert(!radar_is_active(&c, 0)); assert(!radar_is_active(&c, c.expires_at));
  c.discovery = 0; assert(!radar_is_active(&c, now)); c.discovery = 1;
  c.tags = 0xffff; assert(!radar_config_valid(&c)); c.tags = 3;
  puts("PASS: matching, both thresholds, both school gates, stages, consent, expiry");
  uint8_t adv[RADAR_ADV_LENGTH]; radar_encode_adv(&c, p.token, adv); radar_peer_t decoded = {0};
  assert(radar_decode_adv(adv, sizeof(adv), &decoded)); assert(decoded.tags == c.tags); assert(!memcmp(decoded.token, p.token, 8));
  adv[3] = 2; assert(!radar_decode_adv(adv, sizeof(adv), &decoded)); adv[3] = 1;
  adv[9] = 0xff; assert(!radar_decode_adv(adv, sizeof(adv), &decoded));
  assert(!radar_decode_adv(adv, sizeof(adv) - 1, &decoded));
  puts("PASS: advertisement round trip and malformed/version/tag rejection");
  radar_store_init(&store); assert(radar_store_valid(&store));
  assert(radar_store_add(&store, &p, now)); assert(!radar_store_add(&store, &p, now + 599));
  assert(!radar_store_add(&store, &p, now - 1)); assert(radar_store_add(&store, &p, now + 600));
  for (int i = 0; i < 70; i++) { p.token[0] = i; assert(radar_store_add(&store, &p, now + 1200 + i * 600)); }
  assert(store.count == 64); assert(radar_store_valid(&store));
  radar_record_t out[8]; bool more = false; size_t total = 0, n; uint32_t cursor = 0;
  do { n = radar_store_page(&store, cursor, out, 8, &more); total += n; if (n) cursor = out[n-1].sequence; } while(more);
  assert(total == 64); assert(radar_store_page(&store, cursor, out, 8, &more) == 0); assert(!more);
  uint32_t saved_sequence = store.records[store.head].sequence;
  store.records[store.head].sequence = store.records[(store.head + 1) % RADAR_RECORD_CAPACITY].sequence;
  assert(!radar_store_valid(&store));
  store.records[store.head].sequence = saved_sequence;
  assert(radar_store_valid(&store));
  /* The history-only USB reset must keep already issued IDs out of reuse. */
  uint32_t following = store.next_sequence;
  radar_store_init(&store);
  store.next_sequence = following;
  assert(radar_store_valid(&store) && store.count == 0);
  assert(radar_store_page(&store, cursor, out, 8, &more) == 0 && !more);
  assert(radar_store_add(&store, &p, now + 50000));
  assert(radar_store_page(&store, cursor, out, 8, &more) == 1);
  assert(out[0].sequence == following && following > cursor);
  assert(radar_store_valid(&store));
  store.count = 65; assert(!radar_store_valid(&store));
  puts("PASS: dedup, backwards clock, ring overwrite, validation and cursor pagination");
  wire_rx_t rx; wire_reset(&rx);
  const char *json = "{\"cmd\":\"status\",\"protocolVersion\":1}";
  size_t length = strlen(json), frames = (length + 13) / 14;
  for (uint8_t i = 0; i < frames; i++) {
    uint8_t f[20];
    size_t bytes = wire_encode_frame(42, json, length, i, f);
    f[1] = 1;
    assert(bytes <= 20);
    int result = wire_accept(&rx, 1, f, bytes, 1000 + i);
    assert(result == ((size_t)i + 1u == frames));
  }
  assert(rx.id == 42); assert(!strcmp(rx.json, json));
  uint8_t f[20]; size_t bytes = wire_encode_frame(42, json, length, 0, f); f[1] = 1; f[5] = 0;
  assert(wire_accept(&rx, 1, f, bytes, 2000) == -1);
  bytes = wire_encode_frame(42, json, length, 0, f); f[1] = 1;
  assert(wire_accept(&rx, 1, f, bytes, 2000) == 0);
  bytes = wire_encode_frame(42, json, length, 1, f); f[1] = 1;
  assert(wire_accept(&rx, 1, f, bytes, 18000) == -1);
  bytes = wire_encode_frame(42, json, length, 0, f); f[1] = 1;
  assert(wire_accept(&rx, 1, f, bytes, 19000) == 0);
  bytes = wire_encode_frame(42, json, length, 1, f); f[1] = 1;
  assert(wire_accept(&rx, 2, f, bytes, 19001) == -1);
  for (uint8_t i = 0; i < frames; ++i) {
    bytes = wire_encode_frame(42, json, length, i, f); f[1] = 1;
    assert(wire_accept(&rx, 2, f, bytes, 20000 + i) == ((size_t)i + 1u == frames));
  }
  assert(rx.session == 2 && !strcmp(rx.json, json));
  assert(!wire_encode_frame(42, json, WIRE_MAX + 1, 0, f));
  puts("PASS: 20-byte wire framing, reconnect isolation, timeout and bounds");
  puts("All firmware core assertions passed."); return 0;
}
