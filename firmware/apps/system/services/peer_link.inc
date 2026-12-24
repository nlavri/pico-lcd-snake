// Included by network_service.c. Only the network task owns the radio and
// socket. The UI exchanges copies, never pointers into transient app memory.
static struct {
    PeerSnapshot snapshot;
    uint8_t tx[PEER_BYTES];
    bool host, cancel;
    uint16_t pin;
} peer;

static bool peer_start(bool host, uint16_t pin)
{
    if (host) pin = get_rand_32()%10000;
    taskENTER_CRITICAL();
    const bool ok = command_queue && peer.snapshot.status == PEER_OFF &&
        current_snapshot.status != NETWORK_STATUS_UNAVAILABLE &&
        current_snapshot.status != NETWORK_STATUS_SCANNING;
    if (ok)
    {
        memset(&peer,0,sizeof(peer));
        peer.host = host;
        peer.pin = pin;
        peer.snapshot.pin = pin;
        peer.snapshot.status = PEER_STARTING;
    }
    taskEXIT_CRITICAL();
    return ok;
}

static void peer_stop(void)
{
    taskENTER_CRITICAL();
    peer.cancel = true;
    taskEXIT_CRITICAL();
}

static void peer_exchange(const uint8_t *out, PeerSnapshot *in)
{
    taskENTER_CRITICAL();
    memcpy(peer.tx,out,PEER_BYTES);
    *in = peer.snapshot;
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
        peer.snapshot.room = room;
    taskEXIT_CRITICAL();
    return 0;
}

static bool peer_poll(void)
{
    static int fd = -1;
    static uint32_t started, last_tx, last_rx;
    static bool radio_changed, restore;
    taskENTER_CRITICAL();
    PeerStatus status = peer.snapshot.status;
    const bool cancel = peer.cancel, host = peer.host;
    uint16_t room = peer.snapshot.room;
    taskEXIT_CRITICAL();
    if (status == PEER_OFF) return false;
    const uint32_t now = xTaskGetTickCount();
    if (cancel)
    {
        peer_status(PEER_CLOSING);
        if (cyw43_wifi_scan_active(&cyw43_state)) return true;
        if (fd >= 0) lwip_close(fd);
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
    if (status == PEER_SEARCHING && cyw43_wifi_scan_active(&cyw43_state))
        return true;
    if (status == PEER_STARTING || status == PEER_SEARCHING)
    {
        if (!room) { peer_status(PEER_FAILED); return true; }
        snprintf(ssid,sizeof(ssid),"MB-%04u",room);
        snprintf(password,sizeof(password),"Mine-%04u-%04u",room,peer.pin);
        if (host)
            cyw43_arch_enable_ap_mode(ssid,password,CYW43_AUTH_WPA2_AES_PSK);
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
            peer_status(PEER_FAILED);
            return true;
        }
        last_rx = last_tx = now;
        peer_status(PEER_WAITING);
        return true;
    }
    struct sockaddr_in other = {.sin_family=AF_INET,.sin_port=htons(41772)};
    other.sin_addr.s_addr = htonl(host ? 0xc0a80402u : 0xc0a80401u);
    uint8_t packet[PEER_BYTES+5];
    for (int i=0; i<4; i++)
    {
        struct sockaddr_in from = {0};
        socklen_t len = sizeof(from);
        int n = lwip_recvfrom(fd,packet,sizeof(packet),MSG_DONTWAIT,
            (struct sockaddr *)&from,&len);
        if (n < 0) break;
        if (n != PEER_BYTES+4 || from.sin_addr.s_addr != other.sin_addr.s_addr ||
            from.sin_port != other.sin_port || packet[0] != 1 || packet[1] != !host ||
            packet[2] != room/256 || packet[3] != room%256) continue;
        last_rx = now;
        taskENTER_CRITICAL();
        memcpy(peer.snapshot.bytes,packet+4,PEER_BYTES);
        peer.snapshot.received++;
        peer.snapshot.status = PEER_LINKED;
        taskEXIT_CRITICAL();
    }
    if (now-last_rx > pdMS_TO_TICKS(1500)) peer_status(PEER_WAITING);
    if (now-last_tx >= pdMS_TO_TICKS(30))
    {
        last_tx = now;
        packet[0]=1; packet[1]=host; packet[2]=room/256; packet[3]=room%256;
        taskENTER_CRITICAL();
        memcpy(packet+4,peer.tx,PEER_BYTES);
        taskEXIT_CRITICAL();
        lwip_sendto(fd,packet,PEER_BYTES+4,0,(struct sockaddr *)&other,sizeof(other));
    }
    return true;
}
