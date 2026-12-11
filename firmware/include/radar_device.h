#ifndef RADAR_DEVICE_H
#define RADAR_DEVICE_H

#include <stdbool.h>

/* Bluetooth intervals use units of 0.625 ms. */
#define RADAR_ADV_INTERVAL_MIN 400
#define RADAR_ADV_INTERVAL_MAX 480
#define RADAR_SCAN_INTERVAL 320
#define RADAR_SCAN_WINDOW 48
#define RADAR_MATCH_LED_MS 300
#define RADAR_SERIAL_SIZE 20

bool radar_read_serial(char serial[RADAR_SERIAL_SIZE]);

#endif
