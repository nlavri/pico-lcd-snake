#pragma once

#include <stdbool.h>
#include <stdint.h>

// Each update occupies a fresh flash page. The second sector keeps the
// last good copy during erase, including across sequence number wrap.
typedef struct {
    uint32_t magic, sequence, inverted_sequence;
    uint8_t gamma, smooth, inverted_gamma, inverted_smooth;
    // Older pages have erased padding here. Those default to filtering on.
    uint8_t filter, inverted_filter;
} ep0172_settings_t;

static inline ep0172_settings_t ep0172_settings_make(uint32_t sequence,
                                                      uint8_t gamma, bool smooth, bool filter)
{
    return (ep0172_settings_t){0x31565045u, sequence, ~sequence, gamma, smooth,
                               (uint8_t)~gamma, (uint8_t)(255u - smooth),
                               filter, (uint8_t)(255u - filter)};
}

static inline bool ep0172_settings_valid(const ep0172_settings_t *record)
{
    return record->magic == 0x31565045u && record->sequence == ~record->inverted_sequence
        && record->gamma <= 4 && record->smooth <= 1
        && (record->gamma ^ record->inverted_gamma) == 255
        && (record->smooth ^ record->inverted_smooth) == 255
        && ((record->filter == 255 && record->inverted_filter == 255)
            || (record->filter <= 1 && (record->filter ^ record->inverted_filter) == 255));
}

static inline bool ep0172_settings_newer(const ep0172_settings_t *candidate,
                                          const ep0172_settings_t *previous)
{
    return ep0172_settings_valid(candidate) &&
           (!previous || (int32_t)(candidate->sequence - previous->sequence) > 0);
}
