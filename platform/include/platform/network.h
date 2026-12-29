#ifndef PICO_LCD_PLATFORM_NETWORK_H
#define PICO_LCD_PLATFORM_NETWORK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define NETWORK_SSID_CAPACITY 33
#define NETWORK_PASSWORD_CAPACITY 65
#define NETWORK_IP_CAPACITY 16
#define NETWORK_SCAN_RESULT_CAPACITY 8

typedef enum NetworkAuth
{
    NETWORK_AUTH_OPEN,
    NETWORK_AUTH_SECURED,
} NetworkAuth;

typedef enum NetworkStatus
{
    NETWORK_STATUS_UNAVAILABLE,
    NETWORK_STATUS_DISCONNECTED,
    NETWORK_STATUS_SCANNING,
    NETWORK_STATUS_CONNECTING,
    NETWORK_STATUS_CONNECTED,
    NETWORK_STATUS_BAD_PASSWORD,
    NETWORK_STATUS_NOT_FOUND,
    NETWORK_STATUS_ERROR,
} NetworkStatus;

typedef struct NetworkAccessPoint
{
    char ssid[NETWORK_SSID_CAPACITY];
    NetworkAuth auth;
    int16_t rssi;
} NetworkAccessPoint;

typedef struct NetworkSnapshot
{
    NetworkStatus status;
    uint32_t revision;
    char connected_ssid[NETWORK_SSID_CAPACITY];
    char ip_address[NETWORK_IP_CAPACITY];
    NetworkAccessPoint access_points[NETWORK_SCAN_RESULT_CAPACITY];
    size_t access_point_count;
} NetworkSnapshot;

enum { PEER_BYTES = 112 };
#if APP_COOP_QUICK_PIN
enum { PEER_PIN_DIGITS = 1, PEER_PIN_COUNT = 10 };
#else
enum { PEER_PIN_DIGITS = 4, PEER_PIN_COUNT = 10000 };
#endif
typedef enum { PEER_OFF, PEER_STARTING, PEER_SEARCHING, PEER_JOINING,
    PEER_WAITING, PEER_LINKED, PEER_FAILED, PEER_CLOSING } PeerStatus;
typedef struct {
    PeerStatus status;
    uint16_t room;
    uint16_t pin;
    uint32_t received;
    uint8_t bytes[PEER_BYTES];
} PeerSnapshot;

typedef struct {
    uint32_t sent, send_errors, receive_errors, poll_max_ms, send_max_ms, rx_age_ms, rejoin_attempts;
    int station_link;
    int16_t scan_rssi;
    uint16_t channel;
    uint32_t join_ms, first_packet_ms;
    int16_t live_rssi;
    int8_t radio_mode, initial_mode, roaming;
    uint32_t rssi_age_ms, rssi_errors;
} PeerDiagnostics;

typedef struct NetworkServiceApi
{
    void (*get_snapshot)(NetworkSnapshot *snapshot);
    bool (*request_scan)(void);
    bool (*request_connect)(
        const char *ssid,
        const char *password,
        NetworkAuth auth);
    bool (*request_forget)(void);
    // Optional guest discovery while editing the PIN. Finish with peer_start
    // or cancel with peer_stop. No association until the PIN is submitted.
    bool (*peer_discover)(void);
    bool (*peer_start)(bool host, uint16_t pin);
    void (*peer_stop)(void);
    void (*peer_diagnostics)(PeerDiagnostics *out);
    // Either buffer may be NULL for a read-only or write-only mailbox access.
    // Urgent updates may shorten one send interval while the link is healthy.
    void (*peer_exchange)(const uint8_t *out, PeerSnapshot *in, bool urgent);
} NetworkServiceApi;

const char *network_status_name(NetworkStatus status);

#endif
