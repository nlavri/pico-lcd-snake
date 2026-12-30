// Included by network_service.c. Only the network task owns the radio and
// socket. The UI exchanges copies, never pointers into transient app memory.
#include "peer_pacing.h"
#include "peer_radio.h"

// Both boards must agree on mine generation, collision rules and TNT actions.
// Bump this when the simulation or packet layout becomes incompatible.
enum { PEER_GAME_VERSION = 8 };

// Keep a channel fixed for a room's lifetime. USB diagnostics may select
// the next host channel while idle, including the SDK default for comparison.
static const uint8_t peer_channels[] = {11, 1, 6, 3};
static unsigned peer_channel_index;

static struct {
    PeerSnapshot snapshot;
    PeerDiagnostics stats;
    uint8_t tx[PEER_BYTES];
    bool host, cancel, submitted, urgent;
    int radio_command;
#if APP_COOP_SELFTEST
    uint32_t blackout_start;
    bool blackout;
#endif
    uint32_t submitted_at;
    uint16_t pin;
} peer;

#if APP_COOP_SELFTEST
void network_service_test_blackout(void)
{
    const uint32_t now = xTaskGetTickCount();
    taskENTER_CRITICAL();
    peer.blackout_start = now;
    peer.blackout = true;
    taskEXIT_CRITICAL();
}
#endif

bool network_service_peer_radio(int command)
{
    taskENTER_CRITICAL();
    const bool ok = !peer.cancel && !peer.radio_command &&
        (peer.snapshot.status == PEER_LINKED || peer.snapshot.status == PEER_WAITING) &&
        (command == '3' || command == '4' ||
         (!peer.host && (command == 'n' || command == 'o')));
    if (ok) peer.radio_command = command;
    taskEXIT_CRITICAL();
    return ok;
}

static void report_radio(const PeerRadio *radio)
{
    taskENTER_CRITICAL();
    peer.stats.initial_mode = radio->original_mode;
    peer.stats.radio_mode = radio->mode;
    peer.stats.roaming = radio->roam;
    taskEXIT_CRITICAL();
}

unsigned network_service_cycle_peer_channel(void)
{
    unsigned channel = 0;
    taskENTER_CRITICAL();
    if (peer.snapshot.status == PEER_OFF)
    {
        peer_channel_index = (peer_channel_index+1) % (sizeof(peer_channels)/sizeof(peer_channels[0]));
        channel = peer_channels[peer_channel_index];
    }
    taskEXIT_CRITICAL();
    return channel;
}

static bool peer_begin(bool host, uint16_t pin, bool submitted)
{
    if (host) pin = get_rand_32()%PEER_PIN_COUNT;
    else if (pin >= PEER_PIN_COUNT) return false;
    const uint32_t now = xTaskGetTickCount();
    taskENTER_CRITICAL();
    if (!host && submitted && !peer.host && !peer.cancel && !peer.submitted &&
        (peer.snapshot.status == PEER_STARTING || peer.snapshot.status == PEER_SEARCHING))
    {
        peer.pin = pin;
        peer.submitted = true;
        peer.submitted_at = now;
        taskEXIT_CRITICAL();
        return true;
    }
    const bool ok = command_queue && peer.snapshot.status == PEER_OFF &&
        current_snapshot.status != NETWORK_STATUS_UNAVAILABLE &&
        current_snapshot.status != NETWORK_STATUS_SCANNING;
    if (ok)
    {
        memset(&peer,0,sizeof(peer));
        peer.stats.radio_mode = peer.stats.initial_mode = peer.stats.roaming = -1;
        peer.host = host;
        peer.submitted = submitted;
        peer.submitted_at = now;
        if (host) peer.stats.channel = peer_channels[peer_channel_index];
        peer.pin = pin;
        peer.snapshot.pin = pin;
        peer.snapshot.status = PEER_STARTING;
    }
    taskEXIT_CRITICAL();
    return ok;
}

static bool peer_discover(void) { return peer_begin(false,0,false); }
static bool peer_start(bool host, uint16_t pin) { return peer_begin(host,pin,true); }

// Keep diagnostics outside the game state and read only on USB request.
static void peer_diagnostics(PeerDiagnostics *out)
{
    taskENTER_CRITICAL();
    *out = peer.stats;
    peer.stats.poll_max_ms = 0;
    peer.stats.send_max_ms = 0;
    taskEXIT_CRITICAL();
}

static void peer_stop(void)
{
    taskENTER_CRITICAL();
    peer.cancel = true;
    taskEXIT_CRITICAL();
}

static void peer_exchange(const uint8_t *out, PeerSnapshot *in, bool urgent)
{
    taskENTER_CRITICAL();
    if (out)
    {
        memcpy(peer.tx,out,PEER_BYTES);
        // A newer position can replace the payload before the radio polls.
        peer.urgent |= urgent;
    }
    if (in) *in = peer.snapshot;
    taskEXIT_CRITICAL();
}

static void peer_status(PeerStatus status)
{
    taskENTER_CRITICAL();
    peer.snapshot.status = status;
    taskEXIT_CRITICAL();
}

static int find_game(void *ctx, const cyw43_ev_scan_result_t *r)
{
    (void)ctx;
    if (!r || r->ssid_len != 7 || memcmp(r->ssid,"MB-",3)) return 0;
    unsigned room = 0;
    for (int i = 3; i < 7; i++)
    {
        if (r->ssid[i] < '0' || r->ssid[i] > '9') return 0;
        room = room*10 + r->ssid[i]-'0';
    }
    taskENTER_CRITICAL();
    if (peer.snapshot.status == PEER_SEARCHING && !peer.snapshot.room)
    {
        peer.snapshot.room = room;
        peer.stats.channel = r->channel;
        peer.stats.scan_rssi = r->rssi;
    }
    taskEXIT_CRITICAL();
    return 0;
}

static bool peer_poll(void)
{
    static int fd = -1;
    static uint32_t started, last_tx, last_rx, last_poll;
    static uint32_t last_sample, last_signal;
    static PeerRadio radio;
    static bool radio_changed, restore, scanned_after_submit;
    taskENTER_CRITICAL();
    PeerStatus status = peer.snapshot.status;
    const bool cancel = peer.cancel, host = peer.host;
    const bool submitted = peer.submitted;
    const int command = peer.radio_command;
    peer.radio_command = 0;
    uint16_t room = peer.snapshot.room;
    taskEXIT_CRITICAL();
    if (status == PEER_OFF) return false;
    const uint32_t now = xTaskGetTickCount();
    if (cancel)
    {
        peer_status(PEER_CLOSING);
        if (cyw43_wifi_scan_active(&cyw43_state)) return true;
        if (fd >= 0)
        {
            lwip_close(fd);
            if (!radio_leave(&radio)) LOG_ERROR(LOG_COMPONENT,"Wi-Fi mode restore failed");
        }
        fd = -1;
        if (radio_changed)
        {
            cyw43_arch_lwip_begin();
            if (host) cyw43_arch_disable_ap_mode();
            else cyw43_arch_disable_sta_mode();
            cyw43_arch_enable_sta_mode();
            cyw43_arch_lwip_end();
            cyw43_wifi_pm(&cyw43_state,CYW43_DEFAULT_PM);
            if (restore) begin_connect(&active_credentials,credentials_pending_save);
            radio_changed = false;
        }
        peer_status(PEER_OFF);
        return true;
    }
    if (status == PEER_FAILED) return true;
#if APP_COOP_SELFTEST
    taskENTER_CRITICAL();
    if (peer.blackout && (int32_t)(now-peer.blackout_start) >= (int32_t)pdMS_TO_TICKS(2100))
        peer.blackout = false;
    const bool blackout = peer.blackout;
    taskEXIT_CRITICAL();
#endif
    char ssid[16], password[24];
    if (status == PEER_STARTING)
    {
        if (cyw43_wifi_scan_active(&cyw43_state)) return true;
        restore = current_snapshot.status == NETWORK_STATUS_CONNECTED ||
                  current_snapshot.status == NETWORK_STATUS_CONNECTING;
        set_status(NETWORK_STATUS_DISCONNECTED);
        cyw43_arch_lwip_begin();
        cyw43_arch_disable_sta_mode();
        if (!host) cyw43_arch_enable_sta_mode();
        cyw43_arch_lwip_end();
        radio_changed = true;
        started = now;
        if (!host)
        {
            scanned_after_submit = submitted;
            cyw43_wifi_scan_options_t options = {0};
            peer_status(PEER_SEARCHING);
            if (cyw43_wifi_scan(&cyw43_state,&options,NULL,find_game))
                peer_status(PEER_FAILED);
            return true;
        }
        room = 1000 + get_rand_32()%9000;
        taskENTER_CRITICAL();
        peer.snapshot.room = room;
        taskEXIT_CRITICAL();
    }
    if (status == PEER_SEARCHING)
    {
        if (!submitted || cyw43_wifi_scan_active(&cyw43_state)) return true;
        // A host may have opened its room after the keypad scan started.
        taskENTER_CRITICAL();
        room = peer.snapshot.room;
        taskEXIT_CRITICAL();
        if (!room && !scanned_after_submit)
        {
            scanned_after_submit = true;
            cyw43_wifi_scan_options_t options = {0};
            if (cyw43_wifi_scan(&cyw43_state,&options,NULL,find_game))
                peer_status(PEER_FAILED);
            return true;
        }
    }
    if (status == PEER_STARTING || status == PEER_SEARCHING)
    {
        if (!room) { peer_status(PEER_FAILED); return true; }
        snprintf(ssid,sizeof(ssid),"MB-%04u",room);
        snprintf(password,sizeof(password),"Mine-%04u-%04u",room,peer.pin);
        if (host)
        {
            cyw43_wifi_ap_set_channel(&cyw43_state,peer.stats.channel);
            cyw43_arch_enable_ap_mode(ssid,password,CYW43_AUTH_WPA2_AES_PSK);
        }
        else
        {
            ip4_addr_t ip,mask,gw;
            IP4_ADDR(&ip,192,168,4,2);
            IP4_ADDR(&mask,255,255,255,0);
            IP4_ADDR(&gw,192,168,4,1);
            LOCK_TCPIP_CORE();
            struct netif *sta = &cyw43_state.netif[CYW43_ITF_STA];
            dhcp_stop(sta);
            netif_set_addr(sta,&ip,&mask,&gw);
            UNLOCK_TCPIP_CORE();
            if (cyw43_arch_wifi_connect_async(ssid,password,CYW43_AUTH_WPA2_AES_PSK))
            {
                peer_status(PEER_FAILED);
                return true;
            }
        }
        cyw43_wifi_pm(&cyw43_state,CYW43_NONE_PM);
        peer_status(PEER_JOINING);
        started = now;
        return true;
    }
    if (status == PEER_JOINING)
    {
        if (!host && cyw43_tcpip_link_status(&cyw43_state,CYW43_ITF_STA) != CYW43_LINK_UP)
        {
            if (now-started > pdMS_TO_TICKS(16000)) peer_status(PEER_FAILED);
            return true;
        }
        struct sockaddr_in addr = {.sin_family=AF_INET,.sin_port=htons(41772)};
        fd = lwip_socket(AF_INET,SOCK_DGRAM,0);
        if (fd < 0 || lwip_bind(fd,(struct sockaddr *)&addr,sizeof(addr)) != 0)
        {
            if (fd >= 0) lwip_close(fd);
            fd = -1;
            peer_status(PEER_FAILED);
            return true;
        }
        radio_enter(&radio,host);
        report_radio(&radio);
        last_poll = last_rx = last_tx = last_sample = last_signal = xTaskGetTickCount();
        taskENTER_CRITICAL();
        peer.stats.join_ms = (last_poll-peer.submitted_at)*portTICK_PERIOD_MS;
        taskEXIT_CRITICAL();
        peer_status(PEER_WAITING);
        return true;
    }
    if (command)
    {
        radio_select(&radio,command == '3' || command == '4' ? command-'0' : -1,
            command == 'n' ? 0 : command == 'o' ? radio.original_roam : -1);
        report_radio(&radio);
    }
    const uint32_t poll_ms = (now-last_poll)*portTICK_PERIOD_MS;
    last_poll = now;
    const int link = host ? -99 : cyw43_wifi_link_status(&cyw43_state,CYW43_ITF_STA);
    taskENTER_CRITICAL();
    if (poll_ms > peer.stats.poll_max_ms) peer.stats.poll_max_ms = poll_ms;
    peer.stats.station_link = link;
    peer.stats.rx_age_ms = (now-last_rx)*portTICK_PERIOD_MS;
    if (peer.stats.live_rssi) peer.stats.rssi_age_ms = (now-last_signal)*portTICK_PERIOD_MS;
    taskEXIT_CRITICAL();
    struct sockaddr_in other = {.sin_family=AF_INET,.sin_port=htons(41772)};
    other.sin_addr.s_addr = htonl(host ? 0xc0a80402u : 0xc0a80401u);
    uint8_t packet[PEER_BYTES+5];
    for (int i=0; i<4; i++)
    {
        struct sockaddr_in from = {0};
        socklen_t len = sizeof(from);
        int n = lwip_recvfrom(fd,packet,sizeof(packet),MSG_DONTWAIT,
            (struct sockaddr *)&from,&len);
        if (n < 0)
        {
            const int error = pico_lwip_errno;
            if (error != EAGAIN && error != EWOULDBLOCK)
            {
                taskENTER_CRITICAL();
                peer.stats.receive_errors++;
                taskEXIT_CRITICAL();
            }
            break;
        }
        if (n != PEER_BYTES+4 || from.sin_addr.s_addr != other.sin_addr.s_addr ||
            from.sin_port != other.sin_port || packet[0] != PEER_GAME_VERSION || packet[1] != !host ||
            packet[2] != room/256 || packet[3] != room%256) continue;
#if APP_COOP_SELFTEST
        if (blackout) continue;
#endif
        last_rx = now;
        taskENTER_CRITICAL();
        memcpy(peer.snapshot.bytes,packet+4,PEER_BYTES);
        if (!peer.snapshot.received)
            peer.stats.first_packet_ms = (now-peer.submitted_at)*portTICK_PERIOD_MS;
        peer.snapshot.received++;
        peer.snapshot.status = PEER_LINKED;
        taskEXIT_CRITICAL();
    }
    if (now-last_rx > pdMS_TO_TICKS(1500))
    {
        peer_status(PEER_WAITING);
        // Keep the UDP socket and match state across a lost association.
        // Leave an associated station alone during ordinary packet loss.
        if (!host && now-started >= pdMS_TO_TICKS(5000) &&
            cyw43_tcpip_link_status(&cyw43_state,CYW43_ITF_STA) <= CYW43_LINK_DOWN)
        {
            started = now;
            taskENTER_CRITICAL();
            peer.stats.rejoin_attempts++;
            taskEXIT_CRITICAL();
            snprintf(ssid,sizeof(ssid),"MB-%04u",room);
            snprintf(password,sizeof(password),"Mine-%04u-%04u",room,peer.pin);
            cyw43_arch_wifi_connect_async(ssid,password,CYW43_AUTH_WPA2_AES_PSK);
        }
    }
    taskENTER_CRITICAL();
    const bool urgent = peer.urgent;
    taskEXIT_CRITICAL();
    const uint32_t interval_ms = peer_send_interval_ms((now-last_rx)*portTICK_PERIOD_MS,urgent);
#if APP_COOP_SELFTEST
    if (blackout) return true;
#endif
    if (now-last_tx >= pdMS_TO_TICKS(interval_ms))
    {
        packet[0]=PEER_GAME_VERSION; packet[1]=host; packet[2]=room/256; packet[3]=room%256;
        taskENTER_CRITICAL();
        memcpy(packet+4,peer.tx,PEER_BYTES);
        peer.urgent = false;
        taskEXIT_CRITICAL();
        const uint32_t before_send = xTaskGetTickCount();
        const int sent = lwip_sendto(fd,packet,PEER_BYTES+4,MSG_DONTWAIT,
            (struct sockaddr *)&other,sizeof(other));
        // MSG_DONTWAIT does not prevent CYW43 from waiting for TX credits.
        // Pace from completion so a slow send cannot trigger a catch-up burst.
        last_tx = xTaskGetTickCount();
        const uint32_t send_ms = (last_tx-before_send)*portTICK_PERIOD_MS;
        taskENTER_CRITICAL();
        if (send_ms > peer.stats.send_max_ms) peer.stats.send_max_ms = send_ms;
        if (sent == PEER_BYTES+4) peer.stats.sent++;
        else peer.stats.send_errors++;
        taskEXIT_CRITICAL();
    }
    // The AP has no associated upstream BSSID. Only sample a connected
    // guest, after servicing the socket, and avoid IOCTLs during a stall.
    if (!host && now-last_sample >= pdMS_TO_TICKS(1000) && now-last_rx < pdMS_TO_TICKS(100)
        && peer.snapshot.received)
    {
        last_sample = now;
        int32_t dbm = 0;
        const bool ok = !cyw43_wifi_get_rssi(&cyw43_state,&dbm) && dbm >= -127 && dbm < 0;
        taskENTER_CRITICAL();
        if (ok)
        {
            peer.stats.live_rssi = dbm;
            peer.stats.rssi_age_ms = 0;
            last_signal = now;
        }
        else peer.stats.rssi_errors++;
        taskEXIT_CRITICAL();
    }
    return true;
}
