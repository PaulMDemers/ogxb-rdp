#ifndef XBRDP_MCS_H
#define XBRDP_MCS_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    XBRDP_MCS_DEFAULT_WIDTH = 640,
    XBRDP_MCS_DEFAULT_HEIGHT = 480,
    XBRDP_MCS_DEFAULT_DEPTH = 16
};

typedef enum XbRdpMcsStatus {
    XBRDP_MCS_OK = 0,
    XBRDP_MCS_BUFFER_TOO_SMALL,
    XBRDP_MCS_BAD_TPKT,
    XBRDP_MCS_BAD_X224,
    XBRDP_MCS_BAD_BER,
    XBRDP_MCS_NONZERO_RESULT,
    XBRDP_MCS_MISSING_GCC,
    XBRDP_MCS_MISSING_SERVER_NETWORK
} XbRdpMcsStatus;

typedef struct XbRdpMcsResult {
    XbRdpMcsStatus status;
    int mcs_result;
    int called_connect_id;
    uint32_t server_core_version;
    uint32_t server_requested_protocols;
    uint32_t server_early_capability_flags;
    uint32_t encryption_method;
    uint32_t encryption_level;
    uint16_t io_channel_id;
    uint16_t channel_ids[8];
    uint16_t channel_count;
} XbRdpMcsResult;

typedef struct XbRdpMcsJoinResult {
    XbRdpMcsStatus status;
    uint16_t user_channel_id;
    uint16_t requested_channel_id;
    uint16_t joined_channel_id;
    int mcs_result;
} XbRdpMcsJoinResult;

void XbRdpMcsResult_Init(XbRdpMcsResult *result);
void XbRdpMcsJoinResult_Init(XbRdpMcsJoinResult *result);
int XbRdp_BuildMcsConnectInitial(uint8_t *dst,
                                 int dst_size,
                                 uint16_t width,
                                 uint16_t height,
                                 uint16_t depth,
                                 uint32_t selected_protocol,
                                 const char *client_name);
XbRdpMcsStatus XbRdp_ParseMcsConnectResponse(const uint8_t *packet,
                                             int packet_len,
                                             XbRdpMcsResult *result);
int XbRdp_BuildMcsErectDomainRequest(uint8_t *dst, int dst_size);
int XbRdp_BuildMcsAttachUserRequest(uint8_t *dst, int dst_size);
XbRdpMcsStatus XbRdp_ParseMcsAttachUserConfirm(const uint8_t *packet,
                                               int packet_len,
                                               XbRdpMcsJoinResult *result);
int XbRdp_BuildMcsChannelJoinRequest(uint8_t *dst,
                                     int dst_size,
                                     uint16_t initiator,
                                     uint16_t channel_id);
XbRdpMcsStatus XbRdp_ParseMcsChannelJoinConfirm(const uint8_t *packet,
                                                int packet_len,
                                                uint16_t expected_channel_id,
                                                XbRdpMcsJoinResult *result);
const char *XbRdpMcsStatus_Name(XbRdpMcsStatus status);

#ifdef __cplusplus
}
#endif

#endif
