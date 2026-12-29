#pragma once

// Only the network task may change the radio. Keep room settings out of
// saved Wi-Fi credentials and restore the original values on departure.
// SDK 2.3.1 has cyw43_ioctl but predates the upstream mode/roaming helpers.
// Command encoding follows georgerobotics/cyw43-driver src/cyw43_ll.h.
typedef struct {
    int original_mode, mode, original_roam, roam;
    bool mode_dirty, roam_dirty;
} PeerRadio;

static int radio_mode(int requested)
{
#ifdef CYW43_INTERFERE_AUTO
    uint32_t value = UINT32_MAX;
    if (requested >= 0 && cyw43_wifi_set_interference_mode(&cyw43_state,requested)) return -1;
    if (cyw43_wifi_get_interference_mode(&cyw43_state,&value)) return -1;
#else
    enum { GET_MODE = 0x1a6, SET_MODE = 0x1a9 };
    uint32_t value = requested;
    if (requested >= 0 && cyw43_ioctl(&cyw43_state,SET_MODE,sizeof(value),
            (uint8_t *)&value,CYW43_ITF_STA)) return -1;
    value = UINT32_MAX;
    if (cyw43_ioctl(&cyw43_state,GET_MODE,sizeof(value),(uint8_t *)&value,CYW43_ITF_STA))
        return -1;
#endif
    // Broadcom reports AUTO_ACTIVE in bit 7 alongside the selected mode.
    value &= ~0x80u;
    return value <= 4 ? (int)value : -1;
}

static int radio_roaming(int enabled)
{
    uint8_t buf[sizeof("roam_off")+4] = "roam_off";
    if (enabled >= 0)
    {
        buf[sizeof("roam_off")] = !enabled;
        if (cyw43_ioctl(&cyw43_state,CYW43_IOCTL_SET_VAR,sizeof(buf),buf,CYW43_ITF_STA))
            return -1;
        memcpy(buf,"roam_off",sizeof("roam_off"));
        memset(buf+sizeof("roam_off"),0,4);
    }
    if (cyw43_ioctl(&cyw43_state,CYW43_IOCTL_GET_VAR,sizeof(buf),buf,CYW43_ITF_STA) ||
        buf[0] > 1 || buf[1] || buf[2] || buf[3]) return -1;
    return !buf[0];
}

static void radio_select(PeerRadio *r, int mode, int roam)
{
    // A write can succeed even if its readback times out. In that case
    // still restore the saved setting at teardown.
    if (mode >= 0 && r->original_mode >= 0 && r->mode != mode)
    {
        r->mode_dirty = true;
        r->mode = radio_mode(mode);
    }
    if (roam >= 0 && r->original_roam >= 0 && r->roam != roam)
    {
        r->roam_dirty = true;
        r->roam = radio_roaming(roam);
    }
}

static void radio_enter(PeerRadio *r, bool host)
{
    *r = (PeerRadio){0};
    r->original_mode = r->mode = radio_mode(-1);
    r->original_roam = r->roam = host ? -1 : radio_roaming(-1);
    radio_select(r,3,-1);
}

static bool radio_leave(PeerRadio *r)
{
    if (r->mode_dirty) r->mode = radio_mode(r->original_mode);
    if (r->roam_dirty) r->roam = radio_roaming(r->original_roam);
    return r->mode == r->original_mode && r->roam == r->original_roam;
}
