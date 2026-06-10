#ifndef XBRDP_TLS_H
#define XBRDP_TLS_H

#include <stdint.h>

#include "rdp_mcs.h"
#include "rdp_negotiation.h"
#include "rdp_pdu.h"

#ifdef __cplusplus
extern "C" {
#endif

enum {
    XBRDP_TLS_MAX_JOIN_CHANNELS = 12
};

typedef enum XbRdpTlsStatus {
    XBRDP_TLS_OK = 0,
    XBRDP_TLS_CONNECT_FAILED,
    XBRDP_TLS_NEGOTIATION_FAILED,
    XBRDP_TLS_UNEXPECTED_PROTOCOL,
    XBRDP_TLS_MCS_BUILD_FAILED,
    XBRDP_TLS_INIT_FAILED,
    XBRDP_TLS_WRITE_FAILED,
    XBRDP_TLS_READ_FAILED,
    XBRDP_TLS_READ_TIMEOUT,
    XBRDP_TLS_RESPONSE_TOO_LARGE,
    XBRDP_TLS_MCS_PARSE_FAILED,
    XBRDP_TLS_ATTACH_FAILED,
    XBRDP_TLS_CHANNEL_JOIN_FAILED,
    XBRDP_TLS_CLIENT_INFO_FAILED,
    XBRDP_TLS_ACTIVATION_FAILED,
    XBRDP_TLS_SERVER_RESPONSE_FAILED
} XbRdpTlsStatus;

typedef struct XbRdpSession XbRdpSession;

typedef struct XbRdpTlsMcsResult {
    XbRdpTlsStatus status;
    XbRdpProbeResult negotiation;
    XbRdpMcsResult mcs;
    XbRdpMcsJoinResult attach;
    XbRdpMcsJoinResult joins[XBRDP_TLS_MAX_JOIN_CHANNELS];
    XbRdpServerPduInfo license_response;
    XbRdpServerPduInfo demand_active;
    XbRdpServerPduInfo server_response;
    XbRdpServerPduInfo pointer_response;
    XbRdpPointerImage *active_pointer;
    XbRdpPointerImage *pointer_cache;
    int socket_error;
    int tls_error;
    int mcs_request_len;
    int mcs_response_len;
    int client_info_len;
    int confirm_active_len;
    int activation_response_count;
    int live_pdu_count;
    int update_pdu_count;
    int pointer_update_count;
    int pointer_shape_count;
    int pointer_cache_hit_count;
    int pointer_cache_miss_count;
    int pointer_cache_valid_count;
    int pointer_cache_count;
    int input_event_count;
    int license_response_len;
    int demand_active_len;
    int server_response_len;
    int last_pdu_process_ms;
    uint16_t joined_channels[XBRDP_TLS_MAX_JOIN_CHANNELS];
    uint16_t join_count;
    uint16_t tls_version;
    uint16_t tls_cipher_suite;
} XbRdpTlsMcsResult;

void XbRdpTlsMcsResult_Init(XbRdpTlsMcsResult *result);
XbRdpTlsStatus XbRdp_SessionOpen(const char *host,
                                 int port,
                                 const char *domain,
                                 const char *username,
                                 const char *password,
                                 int desktop_width,
                                 int desktop_height,
                                 int desktop_depth,
                                 int connect_timeout_ms,
                                 int io_timeout_ms,
                                 XbRdpSession **session,
                                 XbRdpTlsMcsResult *result);
void XbRdp_SessionClose(XbRdpSession *session);
void XbRdp_SessionSetFramebuffer(XbRdpSession *session,
                                 uint32_t *framebuffer,
                                 int width,
                                 int height);
XbRdpTlsStatus XbRdp_SessionRequestRefresh(XbRdpSession *session,
                                           XbRdpTlsMcsResult *result);
XbRdpTlsStatus XbRdp_SessionSendPointerEvent(XbRdpSession *session,
                                             uint16_t pointer_flags,
                                             uint16_t x,
                                             uint16_t y,
                                             XbRdpTlsMcsResult *result);
XbRdpTlsStatus XbRdp_SessionSendKeyboardEvent(XbRdpSession *session,
                                              uint16_t keyboard_flags,
                                              uint16_t key_code,
                                              XbRdpTlsMcsResult *result);
XbRdpTlsStatus XbRdp_SessionReadNext(XbRdpSession *session,
                                     int poll_timeout_ms,
                                     XbRdpTlsMcsResult *result);
XbRdpTlsStatus XbRdp_TlsMcsProbe(const char *host,
                                 int port,
                                 const char *domain,
                                 const char *username,
                                 const char *password,
                                 int connect_timeout_ms,
                                 int io_timeout_ms,
                                 XbRdpTlsMcsResult *result);
const char *XbRdpTlsStatus_Name(XbRdpTlsStatus status);

#ifdef __cplusplus
}
#endif

#endif
