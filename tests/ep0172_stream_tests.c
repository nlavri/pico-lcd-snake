#include <assert.h>
#include <string.h>
#include "../third_party/rp2040-doom-PicoLCD/src/pico/ep0172/screensaver.h"
#include "../third_party/rp2040-doom-PicoLCD/src/pico/ep0172/flat_filter.h"
#include "../third_party/rp2040-doom-PicoLCD/src/pico/pico-screens/screens/ep0172_stream.h"

static uint8_t src[SOURCE_WIDTH * SOURCE_HEIGHT];
static uint16_t palette[256];

static void test_screensaver(void)
{
    ep0172_saver_t s = {0};
    uint32_t now = UINT32_MAX - 10000000u;
    assert(!ep0172_saver_update(&s, false, false, now));
    assert(!ep0172_saver_update(&s, true, false, now));
    // Crossing the 32-bit microsecond wrap must not shorten the timeout.
    now += 29999999u;
    assert(!ep0172_saver_update(&s, true, false, now) && !s.active);
    assert(!ep0172_saver_update(&s, true, true, now) && !s.active);
    now += 29999999u;
    assert(!ep0172_saver_update(&s, true, false, now) && !s.active);
    assert(!ep0172_saver_update(&s, true, false, ++now) && s.active);
    assert(ep0172_saver_update(&s, true, true, ++now) && !s.active);
    now += 1000000u;
    assert(ep0172_saver_update(&s, true, true, now));
    assert(!ep0172_saver_update(&s, true, false, ++now));
    assert(!ep0172_saver_update(&s, true, true, ++now));
    now += 30000000u;
    assert(!ep0172_saver_update(&s, true, false, now) && s.active);
    assert(!ep0172_saver_update(&s, false, false, ++now) && !s.active);
    now += 90000000u;
    assert(!ep0172_saver_update(&s, false, false, now) && !s.active);
    assert(!ep0172_saver_update(&s, true, false, ++now) && !s.active);

    // Every previous menu and HUD pixel must be replaced, including the
    // bottom rows which normally go through the status bar scaler.
    memset(src, 255, sizeof(src));
    ep0172_saver_draw(src, SOURCE_WIDTH, SOURCE_HEIGHT, 0);
    uint8_t first[sizeof(src)];
    memcpy(first, src, sizeof(src));
    ep0172_saver_draw(src, SOURCE_WIDTH, SOURCE_HEIGHT, 2000);
    unsigned stars = 0;
    for (unsigned i = 0; i < sizeof(src); ++i) {
        assert(first[i] <= 3 && src[i] <= 3);
        if (src[i]) ++stars;
    }
    assert(stars >= 75 && stars <= 107);
    assert(memcmp(first, src, sizeof(src)) != 0);
}

static void test_textures(void)
{
    uint8_t rgb[768], flat[4096];
    ep0172_flat_mips_t m;
    for (unsigned i = 0; i < 768; ++i) rgb[i] = i / 3;
    memset(flat, 173, sizeof(flat));
    ep0172_filter_flat(&m, flat, rgb);
    for (unsigned i = 0; i < sizeof(m); ++i) assert(((uint8_t *)&m)[i] == 173);
    for (unsigned i = 0; i < 4096; ++i) flat[i] = 100 + 8 * (i & 1);
    ep0172_filter_flat(&m, flat, rgb);
    for (unsigned i = 0; i < sizeof(m); ++i) assert(((uint8_t *)&m)[i] == 104);
    assert(ep0172_wall_pair(rgb, 100, 108) == 104);
    rgb[3 * 104] = 255;
    assert(ep0172_wall_pair(rgb, 100, 108) == 100);
    assert(ep0172_flat_level(360 * 65536 - 1, 240) == 0);
    assert(ep0172_flat_level(360 * 65536, 240) == 1);
    assert(ep0172_flat_level(720 * 65536 - 1, 240) == 1);
    assert(ep0172_flat_level(720 * 65536, 240) == 2);
}

static uint16_t sample(unsigned x, unsigned y, bool game, bool smooth)
{
    unsigned sx = (2 * x + 1) * SOURCE_WIDTH / 960;
    unsigned sy = (2 * y + 1) * SOURCE_HEIGHT / 640;
#if DOOM_EP0172_NATIVE
    (void)smooth;
    if (game && y >= 272) {
        sx = 80 + (2 * x + 1) * 320 / 960;
        sy = 288 + (2 * (y - 272) + 1) * 32 / 96;
    }
#else
    if (game && sy >= SOURCE_HEIGHT - 32)
        sx = (SOURCE_WIDTH - 320) / 2 + (2 * x + 1) * 320 / 960;
    else if (game && smooth) {
        double offset = (y + 0.5) * SOURCE_HEIGHT / 320.0 - (sy + 0.5);
        unsigned other = sy;
        if (offset < -0.25 && sy) --other;
        if (offset > 0.25 && sy + 1 < SOURCE_HEIGHT - 32) ++other;
        unsigned a = palette[src[sy * SOURCE_WIDTH + sx]];
        unsigned b = palette[src[other * SOURCE_WIDTH + sx]];
        return (((a >> 11) + (b >> 11)) / 2 << 11) |
               ((((a >> 5) & 63) + ((b >> 5) & 63)) / 2 << 5) |
               (((a & 31) + (b & 31)) / 2);
    }
#endif
    return palette[src[sy * SOURCE_WIDTH + sx]];
}

int main(void)
{
    test_screensaver();
    test_textures();
    ep_stream_map_t map;
    ep_stream_init(&map);
    for (unsigned i = 0; i < 256; ++i) palette[i] = i * 13997u;
    for (unsigned i = 0; i < sizeof(src); ++i) src[i] = i * 17 + (i / SOURCE_WIDTH) * 13;
    for (unsigned mode = 0; mode < 4; ++mode) {
        for (unsigned s = 0; s < EP_STRIP_COUNT; ++s) {
            uint16_t guard[EP_STRIP_COLS * 320 + 2] = {0};
            guard[0] = guard[1 + EP_STRIP_COLS * 320] = 0x1345;
            ep_stream_strip(guard + 1, &map, src, palette, s, mode & 1, mode & 2);
            assert(guard[0] == 0x1345 && guard[1 + EP_STRIP_COLS * 320] == 0x1345);
            for (unsigned i = 0; i < EP_STRIP_COLS * 320; ++i) {
                unsigned x = s * EP_STRIP_COLS + i / 320;
                assert(__builtin_bswap16(guard[i+1]) == sample(x, i%320, mode & 1, mode & 2));
            }
        }
    }
#if DOOM_EP0172_NATIVE
    static uint8_t melt[sizeof(src)];
    memcpy(melt, src, sizeof(src));
    ep_stream_expand_hud(melt, &map);
    for (unsigned i = 0; i < sizeof(src); ++i)
        assert(palette[melt[i]] == sample(i%480, i/480, true, false));
#endif
}
