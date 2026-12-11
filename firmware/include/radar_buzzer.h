#ifndef RADAR_BUZZER_H
#define RADAR_BUZZER_H

#include <stdbool.h>
#include <stdint.h>

struct device;
struct radar_buzzer_config {
  uint32_t frequency_hz, duration_ms, duty_permille, on_match;
};

struct radar_buzzer_status {
  bool ready, active, fault;
  uint32_t completed;
};

void radar_buzzer_init(const struct device *gpio);
void radar_buzzer_poll(void);
bool radar_buzzer_start(void);
void radar_buzzer_stop(void);
const struct radar_buzzer_config *radar_buzzer_config(void);
int radar_buzzer_configure(const struct radar_buzzer_config *config);
struct radar_buzzer_status radar_buzzer_status(void);

#endif
