#ifndef PICO_LCD_PLATFORM_PREFERENCES_H
#define PICO_LCD_PLATFORM_PREFERENCES_H

#include <stdbool.h>
#include <stdint.h>

typedef struct PlatformPreferences
{
    uint8_t accent_index;
    uint8_t brightness_percent;
} PlatformPreferences;

// Legacy region unlock shared across profiles. Zero is the first region.
uint8_t platform_mine_region(void);

bool platform_preferences_load(PlatformPreferences *preferences);
bool platform_preferences_save(const PlatformPreferences *preferences);

#endif
