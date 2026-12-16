#include <zephyr.h>
#include <device.h>
#include <drivers/gpio.h>
#include <hal/nrf_pwm.h>
#include <settings/settings.h>
#include <errno.h>
#include <string.h>
#include "radar_buzzer.h"

#define BUZZER_PIN DT_PROP(DT_NODELABEL(pwm0), ch0_pin)
#define PWM_CLOCK_HZ 16000000u

BUILD_ASSERT(!DT_NODE_HAS_STATUS(DT_NODELABEL(pwm0), okay), "PWM0 is dedicated to the buzzer");
BUILD_ASSERT(BUZZER_PIN == 13, "Use the validated no-COB buzzer pin");
BUILD_ASSERT(sizeof(struct radar_buzzer_config) == 16, "Keep the buzzer settings layout");

/* EasyDMA reads the sample from RAM. Bit 15 selects active-high pulses. */
static nrf_pwm_values_common_t sample;
static struct radar_buzzer_config configuration = {
  .frequency_hz = 4000, .duration_ms = 100, .duty_permille = 125, .on_match = 1
};
static struct radar_buzzer_status status;
static int64_t stop_deadline;

static bool valid_config(const struct radar_buzzer_config *candidate) {
  return candidate->frequency_hz >= 3800 && candidate->frequency_hz <= 4200
    && candidate->duration_ms >= 20 && candidate->duration_ms <= 500
    && candidate->duty_permille >= 10 && candidate->duty_permille <= 125
    && candidate->on_match <= 1;
}

static int load_config(const char *name, size_t length, settings_read_cb read, void *argument) {
  if (strcmp(name, "config")) return -ENOENT;
  struct radar_buzzer_config candidate;
  if (length != sizeof(candidate) || read(argument, &candidate, sizeof(candidate)) != sizeof(candidate)
      || !valid_config(&candidate)) return -EINVAL;
  configuration = candidate;
  return 0;
}
SETTINGS_STATIC_HANDLER_DEFINE(radar_buzzer, "buzzer", NULL, load_config, NULL, NULL);

void radar_buzzer_init(const struct device *gpio) {
  if (!gpio || !device_is_ready(gpio) || gpio_pin_configure(gpio, BUZZER_PIN, GPIO_OUTPUT_LOW)) return;
  uint32_t pins[4] = {
    BUZZER_PIN, NRF_PWM_PIN_NOT_CONNECTED, NRF_PWM_PIN_NOT_CONNECTED, NRF_PWM_PIN_NOT_CONNECTED
  };
  const nrf_pwm_sequence_t sequence = { .values.p_common = &sample, .length = 1 };
  nrf_pwm_pins_set(NRF_PWM0, pins);
  nrf_pwm_decoder_set(NRF_PWM0, NRF_PWM_LOAD_COMMON, NRF_PWM_STEP_AUTO);
  nrf_pwm_sequence_set(NRF_PWM0, 0, &sequence);
  nrf_pwm_sequence_set(NRF_PWM0, 1, &sequence);
  nrf_pwm_shorts_set(NRF_PWM0, NRF_PWM_SHORT_LOOPSDONE_STOP_MASK);
  status.ready = true;
}

void radar_buzzer_poll(void) {
  if (!status.active) return;
  if (nrf_pwm_event_check(NRF_PWM0, NRF_PWM_EVENT_STOPPED)) {
    status.completed++;
  } else if (k_uptime_get() >= stop_deadline) {
    nrf_pwm_task_trigger(NRF_PWM0, NRF_PWM_TASK_STOP);
    status.fault = true;
  } else {
    return;
  }
  nrf_pwm_disable(NRF_PWM0);
  status.active = false;
}

bool radar_buzzer_start(void) {
  radar_buzzer_poll();
  if (!status.ready || status.active) return false;
  uint16_t period = (PWM_CLOCK_HZ + configuration.frequency_hz / 2) / configuration.frequency_hz;
  uint16_t compare = period * configuration.duty_permille / 1000u;
  /* One loop plays both one-period sequences. Round to a complete loop. */
  uint16_t loops = (configuration.frequency_hz * configuration.duration_ms + 1000u) / 2000u;
  sample = 0x8000u | compare;
  nrf_pwm_configure(NRF_PWM0, NRF_PWM_CLK_16MHz, NRF_PWM_MODE_UP, period);
  nrf_pwm_loop_set(NRF_PWM0, loops);
  nrf_pwm_event_clear(NRF_PWM0, NRF_PWM_EVENT_STOPPED);
  nrf_pwm_event_clear(NRF_PWM0, NRF_PWM_EVENT_LOOPSDONE);
  stop_deadline = k_uptime_get() + configuration.duration_ms + 75;
  status.active = true;
  status.fault = false;
  nrf_pwm_enable(NRF_PWM0);
  nrf_pwm_task_trigger(NRF_PWM0, NRF_PWM_TASK_SEQSTART0);
  return true;
}

void radar_buzzer_stop(void) {
  radar_buzzer_poll();
  if (!status.active) return;
  nrf_pwm_task_trigger(NRF_PWM0, NRF_PWM_TASK_STOP);
  nrf_pwm_disable(NRF_PWM0);
  status.active = false;
}

const struct radar_buzzer_config *radar_buzzer_config(void) {
  return &configuration;
}

int radar_buzzer_configure(const struct radar_buzzer_config *candidate) {
  if (!valid_config(candidate)) return -EINVAL;
  radar_buzzer_poll();
  if (status.active) return -EBUSY;
  if (!memcmp(&configuration, candidate, sizeof(configuration))) return 0;
  int result = settings_save_one("buzzer/config", candidate, sizeof(*candidate));
  if (!result) configuration = *candidate;
  return result;
}

struct radar_buzzer_status radar_buzzer_status(void) {
  radar_buzzer_poll();
  return status;
}
