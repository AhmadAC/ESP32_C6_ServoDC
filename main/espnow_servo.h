#pragma once
// ESP-NOW link for the EspWatch / Watch Servo App.
// Listens for 'W','S' broadcast discovery from the watch on channel 1,
// responds with unicast status packets, and processes live angle/pin commands.

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

void espnow_servo_init(void);

// true once a watch has been discovered and its MAC adopted as the peer
bool espnow_servo_peer_active(void);

#ifdef __cplusplus
}
#endif