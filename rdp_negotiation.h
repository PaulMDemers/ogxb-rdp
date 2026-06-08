#ifndef XBRDP_NEGOTIATION_H
#define XBRDP_NEGOTIATION_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    XBRDP_PROTOCOL_RDP = 0x00000000u,
    XBRDP_PROTOCOL_SSL = 0x00000001u,
    XBRDP_PROTOCOL_HYBRID = 0x00000002u,
    XBRDP_PROTOCOL_HYBRID_EX = 0x00000008u
};

typedef enum XbRdpProbeStatus {
    XBRDP_PROBE_OK = 0,
    XBRDP_PROBE_CONNECT_FAILED,
    XBRDP_PROBE_SEND_FAILED,
    XBRDP_PROBE_RECV_FAILED,
    XBRDP_PROBE_BAD_TPKT,
    XBRDP_PROBE_BAD_X224,
    XBRDP_PROBE_NEGOTIATION_FAILURE,
    XBRDP_PROBE_NO_NEGOTIATION_DATA
} XbRdpProbeStatus;

typedef struct XbRdpProbeResult {
    XbRdpProbeStatus status;
    uint32_t requested_protocols;
    uint32_t selected_protocol;
    uint32_t failure_code;
    int socket_error;
    uint16_t tpkt_length;
    uint8_t x224_type;
} XbRdpProbeResult;

void XbRdpProbeResult_Init(XbRdpProbeResult *result);
XbRdpProbeStatus XbRdp_NegotiationProbe(const char *host,
                                        int port,
                                        const char *username,
                                        uint32_t requested_protocols,
                                        int connect_timeout_ms,
                                        int io_timeout_ms,
                                        XbRdpProbeResult *result);
const char *XbRdpProbeStatus_Name(XbRdpProbeStatus status);
const char *XbRdpProtocol_Name(uint32_t protocol);
const char *XbRdpFailure_Name(uint32_t failure_code);

#ifdef __cplusplus
}
#endif

#endif
