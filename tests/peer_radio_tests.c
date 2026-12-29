#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

enum { CYW43_ITF_STA = 0, CYW43_IOCTL_SET_VAR = 0x20f, CYW43_IOCTL_GET_VAR = 0x20c };
static int cyw43_state;
static uint32_t mode = 4;
static bool roam_off, fail_mode_read, fail_roam_read;
static unsigned writes;

static int cyw43_ioctl(int *state, uint32_t cmd, size_t len, uint8_t *buf, uint32_t iface)
{
    assert(state == &cyw43_state && iface == CYW43_ITF_STA);
    if (cmd == 0x1a6 || cmd == 0x1a9)
    {
        assert(len == sizeof(mode));
        if (cmd == 0x1a6)
        {
            if (fail_mode_read) return -1;
            uint32_t active = mode | 0x80;
            memcpy(buf,&active,len);
        }
        else
        {
            memcpy(&mode,buf,len);
            writes++;
        }
        return 0;
    }
    assert(len == 13 && !memcmp(buf,"roam_off",9));
    if (cmd == CYW43_IOCTL_SET_VAR)
    {
        assert(buf[9] <= 1 && !buf[10] && !buf[11] && !buf[12]);
        roam_off = buf[9];
        writes++;
        memset(buf,0,len);
    }
    else
    {
        assert(cmd == CYW43_IOCTL_GET_VAR);
        if (fail_roam_read) return -1;
        memset(buf,0,len);
        buf[0] = roam_off;
    }
    return 0;
}

#include "../firmware/apps/system/services/peer_radio.h"

int main(void)
{
    PeerRadio r;
    radio_enter(&r,false);
    assert(r.original_mode == 4 && r.mode == 3 && r.roam == 1 && writes == 1);
    radio_select(&r,4,0);
    assert(mode == 4 && roam_off && writes == 3);
    radio_select(&r,3,-1);
    assert(radio_leave(&r) && mode == 4 && !roam_off);
    radio_enter(&r,true);
    assert(r.mode == 3 && r.roam == -1);
    radio_select(&r,-1,0);
    assert(!roam_off && radio_leave(&r) && mode == 4);
    fail_mode_read = fail_roam_read = true;
    writes = 0;
    radio_enter(&r,false);
    radio_select(&r,3,0);
    assert(writes == 0 && r.mode == -1 && r.roam == -1 && radio_leave(&r));
    fail_mode_read = fail_roam_read = false;
    mode = 3;
    radio_enter(&r,false);
    fail_mode_read = true;
    radio_select(&r,4,-1);
    assert(r.mode == -1 && mode == 4);
    fail_mode_read = false;
    assert(radio_leave(&r) && mode == 3);
}
