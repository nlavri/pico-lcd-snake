#ifndef PICO_LCD_NETWORK_SERVICE_H
#define PICO_LCD_NETWORK_SERVICE_H

#include <stdbool.h>

#include "platform/network.h"
#include "platform/weather.h"

bool network_service_start(void);
// Wi-Fi builds only. Returns zero if a room is already active.
unsigned network_service_cycle_peer_channel(void);
bool network_service_peer_radio(int command);
#if APP_COOP_SELFTEST
void network_service_test_blackout(void);
#endif
const NetworkServiceApi *network_service_api(void);
const WeatherServiceApi *weather_service_api(void);

#endif
