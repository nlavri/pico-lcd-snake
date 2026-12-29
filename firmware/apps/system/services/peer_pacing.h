#pragma once

#include <stdbool.h>
#include <stdint.h>

// The mailbox retains only the newest datagram. Avoid filling the radio's
// transmit queue with redundant snapshots when the peer has gone quiet.
static inline uint32_t peer_send_interval_ms(uint32_t silence_ms, bool urgent)
{
    if (silence_ms >= 500) return 125;
    if (silence_ms >= 150) return 60;
    if (urgent && silence_ms < 100) return 15;
    return 30;
}
