#include <drivers/hwinfo.h>
#include <tinycrypt/sha256.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "radar_device.h"

bool radar_read_serial(char serial[RADAR_SERIAL_SIZE]) {
  static const uint8_t domain[] = "UniversityRadar.serial.v1";
  uint8_t hardware_id[8], digest[TC_SHA256_DIGEST_SIZE];
  struct tc_sha256_state_struct hash;
  if (hwinfo_get_device_id(hardware_id, sizeof(hardware_id)) != sizeof(hardware_id)
      || !tc_sha256_init(&hash)
      || !tc_sha256_update(&hash, domain, sizeof(domain) - 1)
      || !tc_sha256_update(&hash, hardware_id, sizeof(hardware_id))
      || !tc_sha256_final(digest, &hash)) return false;
  memcpy(serial, "UR-", 3);
  for (size_t i = 0; i < 8; i++) snprintf(serial + 3 + 2 * i, 3, "%02X", digest[i]);
  return true;
}
