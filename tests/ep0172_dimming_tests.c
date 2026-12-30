#include <assert.h>
#include <stdint.h>

#include "../platform/boards/geeekpi_ep0172/dimming.h"

int main(void)
{
    assert(ep0172_gain(100) == 32 && ep0172_gain(255) == 32);
    unsigned last = 0;
    for (unsigned percent = 10; percent <= 100; percent += 10)
    {
        const unsigned gain = ep0172_gain(percent);
        assert(gain > last && gain <= 32);
        last = gain;
        for (unsigned rgb = 0; rgb <= 0xffff; ++rgb)
        {
            const unsigned r = ((rgb >> 11) * gain + 16) / 32;
            const unsigned g = (((rgb >> 5) & 63) * gain + 16) / 32;
            const unsigned b = ((rgb & 31) * gain + 16) / 32;
            const uint16_t wire = __builtin_bswap16(rgb);
            const uint16_t dimmed = ep0172_dim_pixel(wire, gain);
            assert(__builtin_bswap16(dimmed) == ((r << 11) | (g << 5) | b));
            if (percent == 100) assert(dimmed == wire);
        }
    }
}
