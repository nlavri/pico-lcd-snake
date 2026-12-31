// Included only by the native USB bench build, after the renderer helpers.
// Exercise the ordinary two-core column renderer with local poses. The
// boot menu keeps gameplay paused. No player, ammo or save data is edited.
extern "C" void R_DrawPSprite(pspdef_t *);
extern "C" int8_t *spritelights;

namespace {
struct WeaponCase {
    const char *name;
    int first, last, up, down, flash, firing;
};
constexpr WeaponCase cases[] = {
    {"fist", S_PUNCH, S_PUNCH5, S_PUNCHUP, S_PUNCHDOWN, 0, 0},
    {"pistol", S_PISTOL, S_PISTOLFLASH, S_PISTOLUP, S_PISTOLDOWN, S_PISTOLFLASH, S_PISTOL2},
    {"shotgun", S_SGUN, S_SGUNFLASH2, S_SGUNUP, S_SGUNDOWN, S_SGUNFLASH1, S_SGUN2},
    {"chaingun", S_CHAIN, S_CHAINFLASH2, S_CHAINUP, S_CHAINDOWN, S_CHAINFLASH1, S_CHAIN1},
    {"rocket", S_MISSILE, S_MISSILEFLASH4, S_MISSILEUP, S_MISSILEDOWN, S_MISSILEFLASH1, S_MISSILE1},
    {"chainsaw", S_SAW, S_SAW3, S_SAWUP, S_SAWDOWN, 0, 0},
    {"plasma", S_PLASMA, S_PLASMAFLASH2, S_PLASMAUP, S_PLASMADOWN, S_PLASMAFLASH1, S_PLASMA1},
    {"bfg", S_BFG, S_BFGFLASH2, S_BFGUP, S_BFGDOWN, S_BFGFLASH1, S_BFG2},
    {"super_shotgun", S_DSGUN, S_DSGUNFLASH2, S_DSGUNUP, S_DSGUNDOWN, S_DSGUNFLASH1, S_DSGUN2},
};
static_assert(count_of(cases) == NUMWEAPONS, "Add a test for each weapon");
constexpr uint8_t weapon_background = 78;
constexpr unsigned bob_frames = 8;
struct {
    unsigned index, pose, frames, pixels, errors, failures, tested;
    int state, body, flash, light;
    fixed_t sx, sy;
    bool active, pending;
} test;

void next_weapon()
{
    while (test.index < count_of(cases)) {
        const auto &w = cases[test.index];
        if (!sprite_numframes(states[w.first].sprite)) {
            printf("WEAPON %s absent\n", w.name);
            ++test.index;
            continue;
        }
        for (int i = w.first; i <= w.last; ++i) {
            const auto &s = states[i];
            unsigned frame = s.frame & FF_FRAMEMASK;
            if (frame >= (unsigned)sprite_numframes(s.sprite) ||
                sprite_frame(s.sprite, frame) >= numspritelumps) {
                printf("WEAPON %s missing_state=%d\n", w.name, i);
                ++test.failures;
                ++test.index;
                break;
            }
            if (i == w.last) {
                test.pose = test.frames = test.pixels = test.errors = 0;
                test.state = w.first;
                test.active = true;
                return;
            }
        }
    }
    test.active = false;
    printf("WEAPON done tested=%u failures=%u\n", test.tested, test.failures);
}

// Decode every opaque source row using the scalar Huffman reader. Preserve
// transparent gaps explicitly instead of packing posts like the fast path.
bool reference_column(const patch_decode_info &p, unsigned col, int16_t *rows)
{
    const unsigned height = patch_height(p.patch);
    const auto offsets = p.col_offsets;
    if (col >= p.w) return false;
    if (offsets[col] >= 0xff00) col = offsets[col] & 255;
    if (col >= p.w || offsets[col] >= 0xff00) return false;
    unsigned next = col + 1;
    while (next < p.w && offsets[next] >= 0xff00) ++next;
    const unsigned unit = patch_byte_addressed(p.patch) ? 8 : 1;
    const uint8_t *data = p.patch + p.data_index;
    th_bit_input bits;
    th_bit_input_init_bit_offset(&bits, data, offsets[col] * unit);
    th_backwards_bit_input mask = {};
    if (!patch_fully_opaque(p.patch))
        th_backwards_bit_input_init_bit_offset(&mask, data, offsets[next] * unit);
    std::fill_n(rows, height, -1);
    int prev = -1;
    for (unsigned y = 0; y < height;) {
        unsigned end = height;
        if (!patch_fully_opaque(p.patch)) {
            y += th_read_backwards_bits(&mask, bitcount8(height - y));
            if (y == height) break;
            if (y > height) return false;
            end = y + th_read_backwards_bits(&mask, bitcount8(height - y));
            if (end <= y || end > height) return false;
        }
        while (y < end) {
            int value = p.header.encoding ? th_decode_16(p.decoder, &bits) : th_decode(p.decoder, &bits);
            if (value >= 256) {
                if (prev < 0 || value > 262) return false;
                value = (prev + value - 259) & 255;
            }
            rows[y++] = prev = value;
        }
    }
    return true;
}

// Reuse retired geometry memory after both cores finish. Keep the two
// decoder descriptions local to this frame, including muzzle flashes.
void check_weapon_frame()
{
    const auto &w = cases[test.index];
    const int ids[] = {test.body, test.flash};
    const int layers = test.flash ? 2 : 1;
    patch_decode_info p[2] = {};
    int left[2], right[2], origin[2], light[2];
    for (int k = 0; k < layers; ++k) {
        const auto &s = states[ids[k]];
        int lump = sprite_frame(s.sprite, s.frame & FF_FRAMEMASK);
        get_patch_decoder(firstspritelump + lump, p, k, layers);
        int meta = whd_sprite_meta[lump];
        int top = (((meta >> 10) & 1023) ^ 512) - 512;
        int64_t start = (int64_t)test.sx - (meta >> 21) * FRACUNIT;
        left[k] = (start * SCREENWIDTH / 320) >> FRACBITS;
        right[k] = ((start + p[k].w * FRACUNIT) * SCREENWIDTH / 320) >> FRACBITS;
        origin[k] = ((100 + top) * FRACUNIT + FRACUNIT/2 - test.sy) & ~127;
        light[k] = (s.frame & FF_FULLBRIGHT) ? 0 : test.light;
    }
    auto rows = reinterpret_cast<int16_t (*)[256]>(visplane_bit);
    static_assert(sizeof(visplane_bit) >= 2 * 256 * sizeof(int16_t), "reference columns");
    const int step = 320 * FRACUNIT / SCREENWIDTH;
    unsigned visible = 0;
    for (int x = 0; x < SCREENWIDTH; ++x) {
        bool present[2] = {};
        for (int k = 0; k < layers; ++k) {
            if (x < left[k] || x >= right[k]) continue;
            unsigned col = ((x - left[k]) * step) >> FRACBITS;
            if (!p[k].decoder || col >= p[k].w) { ++test.errors; continue; }
            present[k] = reference_column(p[k], col, rows[k]);
            if (!present[k]) ++test.errors;
        }
        for (int y = 0; y < SCREENHEIGHT; ++y) {
            int expected = weapon_background;
            // At equal depth the first weapon post owns the pixel.
            for (int k = 0; k < layers && y < MAIN_VIEWHEIGHT; ++k) {
                if (!present[k]) continue;
                int row = (origin[k] + (y - MAIN_VIEWHEIGHT/2) * step) >> FRACBITS;
                if (row < 0 || row >= patch_height(p[k].patch) || rows[k][row] < 0) continue;
                expected = colormaps[light[k] * 256 + rows[k][row]];
                ++visible;
                break;
            }
            int actual = render_frame_buffer[y * SCREENWIDTH + x];
            if (expected != actual && !test.errors++)
                printf("WEAPON mismatch state=%d pose=%u x=%d y=%d expected=%d actual=%d\n",
                       test.state, test.pose, x, y, expected, actual);
        }
    }
    if (!visible && test.pose == 0 && test.state != w.up) ++test.errors;
    test.pixels += visible;
    ++test.frames;
    unsigned poses = test.state == w.up || test.state == w.down ? 17 : bob_frames;
    if (w.flash && test.state >= w.flash) poses *= 2;
    if (++test.pose < poses) return;
    test.pose = 0;
    if (++test.state <= w.last) return;
    printf("WEAPON %s frames=%u pixels=%u errors=%u\n", w.name, test.frames, test.pixels, test.errors);
    ++test.tested;
    if (test.errors || !test.pixels) ++test.failures;
    ++test.index;
    next_weapon();
}
} // namespace

void pd_test_weapons()
{
    if (test.active || test.pending || gamestate != GS_LEVEL || !menuactive || inhelpscreens || automapactive) {
        printf("WEAPON busy\n");
        return;
    }
    // The USB poll can run between scene setup and rasterization.
    test.pending = true;
}

static void begin_weapon_test_frame()
{
    if (!test.pending) return;
    test = {};
    printf("WEAPON begin %dx%d\n", SCREENWIDTH, SCREENHEIGHT);
    next_weapon();
}

bool pd_weapon_test_active() { return test.active; }

extern "C" void pd_draw_weapon_test()
{
    const auto &w = cases[test.index];
    int state = test.state;
    test.light = spritelights[MAXLIGHTSCALE - 1];
    test.sx = FRACUNIT;
    test.sy = 32 * FRACUNIT;
    if (state == w.up || state == w.down) {
        test.sy += (state == w.up ? 16 - test.pose : test.pose) * 6 * FRACUNIT;
    } else if (test.pose % bob_frames) {
        int angle = ((test.pose % bob_frames) * 9 * 128) & FINEMASK;
        test.sx += 16 * finecosine(angle);
        test.sy += 16 * finesine(angle & (FINEANGLES / 2 - 1));
    }
    test.flash = 0;
    if (w.flash && state >= w.flash && test.pose >= bob_frames) {
        test.flash = state;
        state = w.firing + (w.first == S_CHAIN && state == S_CHAINFLASH2);
    }
    test.body = state;
    pspdef_t pose = {&states[state], 1, test.sx, test.sy};
    R_DrawPSprite(&pose);
    if (test.flash) {
        pose.state = &states[test.flash];
        R_DrawPSprite(&pose);
    }
}
