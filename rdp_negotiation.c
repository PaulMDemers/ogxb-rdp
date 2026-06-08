#include "rdp_negotiation.h"

#include <errno.h>
#include <lwip/netdb.h>
#include <lwip/sockets.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#define X224_TPDU_CONNECTION_REQUEST 0xE0u
#define X224_TPDU_CONNECTION_CONFIRM 0xD0u
#define X224_TPDU_DISCONNECT_REQUEST 0x80u

#define RDP_NEG_REQ 0x01u
#define RDP_NEG_RSP 0x02u
#define RDP_NEG_FAILURE 0x03u

#define RDP_NEG_FAILURE_SSL_REQUIRED_BY_SERVER 0x00000001u
#define RDP_NEG_FAILURE_SSL_NOT_ALLOWED_BY_SERVER 0x00000002u
#define RDP_NEG_FAILURE_SSL_CERT_NOT_ON_SERVER 0x00000003u
#define RDP_NEG_FAILURE_INCONSISTENT_FLAGS 0x00000004u
#define RDP_NEG_FAILURE_HYBRID_REQUIRED_BY_SERVER 0x00000005u
#define RDP_NEG_FAILURE_SSL_WITH_USER_AUTH_REQUIRED 0x00000006u

static uint16_t read_u16_be(const uint8_t *src)
{
    return (uint16_t)(((uint16_t)src[0] << 8) | src[1]);
}

static uint16_t read_u16_le(const uint8_t *src)
{
    return (uint16_t)(src[0] | ((uint16_t)src[1] << 8));
}

static uint32_t read_u32_le(const uint8_t *src)
{
    return ((uint32_t)src[0]) |
           ((uint32_t)src[1] << 8) |
           ((uint32_t)src[2] << 16) |
           ((uint32_t)src[3] << 24);
}

static void write_u16_be(uint8_t *dst, uint16_t value)
{
    dst[0] = (uint8_t)(value >> 8);
    dst[1] = (uint8_t)(value & 0xFFu);
}

static void write_u16_le(uint8_t *dst, uint16_t value)
{
    dst[0] = (uint8_t)(value & 0xFFu);
    dst[1] = (uint8_t)(value >> 8);
}

static void write_u32_le(uint8_t *dst, uint32_t value)
{
    dst[0] = (uint8_t)(value & 0xFFu);
    dst[1] = (uint8_t)((value >> 8) & 0xFFu);
    dst[2] = (uint8_t)((value >> 16) & 0xFFu);
    dst[3] = (uint8_t)((value >> 24) & 0xFFu);
}

void XbRdpProbeResult_Init(XbRdpProbeResult *result)
{
    if (result == NULL) {
        return;
    }

    memset(result, 0, sizeof(*result));
    result->status = XBRDP_PROBE_CONNECT_FAILED;
    result->socket_error = 0;
}

static bool set_socket_nonblocking(int fd, bool nonblocking, int *socket_error)
{
    unsigned long value = nonblocking ? 1u : 0u;
    if (ioctlsocket(fd, FIONBIO, &value) != 0) {
        if (socket_error != NULL) {
            *socket_error = errno;
        }
        return false;
    }
    return true;
}

static bool wait_for_socket(int fd, bool write_ready, int timeout_ms, int *socket_error)
{
    fd_set fds;
    struct timeval timeout;
    int ready;

    FD_ZERO(&fds);
    FD_SET(fd, &fds);
    timeout.tv_sec = timeout_ms / 1000;
    timeout.tv_usec = (timeout_ms % 1000) * 1000;

    if (write_ready) {
        ready = select(fd + 1, NULL, &fds, NULL, &timeout);
    } else {
        ready = select(fd + 1, &fds, NULL, NULL, &timeout);
    }

    if (ready <= 0 || !FD_ISSET(fd, &fds)) {
        if (socket_error != NULL) {
            *socket_error = ready < 0 ? errno : 0;
        }
        return false;
    }

    return true;
}

static int connect_tcp(const char *host, int port, int timeout_ms, int *socket_error)
{
    struct addrinfo hints;
    struct addrinfo *result = NULL;
    struct addrinfo *addr = NULL;
    char port_text[16];
    int fd = -1;

    if (socket_error != NULL) {
        *socket_error = 0;
    }

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;

    snprintf(port_text, sizeof(port_text), "%d", port);
    if (getaddrinfo(host, port_text, &hints, &result) != 0) {
        if (socket_error != NULL) {
            *socket_error = errno;
        }
        return -1;
    }

    for (addr = result; addr != NULL; addr = addr->ai_next) {
        fd = socket(addr->ai_family, addr->ai_socktype, addr->ai_protocol);
        if (fd < 0) {
            if (socket_error != NULL) {
                *socket_error = errno;
            }
            continue;
        }

        set_socket_nonblocking(fd, true, socket_error);
        if (connect(fd, addr->ai_addr, addr->ai_addrlen) == 0) {
            set_socket_nonblocking(fd, false, socket_error);
            break;
        }

        if (errno == EINPROGRESS || errno == EWOULDBLOCK || errno == EALREADY) {
            int connect_error = 0;
            socklen_t connect_error_len = sizeof(connect_error);

            if (wait_for_socket(fd, true, timeout_ms, socket_error) &&
                getsockopt(fd, SOL_SOCKET, SO_ERROR, &connect_error, &connect_error_len) == 0 &&
                connect_error == 0) {
                set_socket_nonblocking(fd, false, socket_error);
                break;
            }

            if (socket_error != NULL && connect_error != 0) {
                *socket_error = connect_error;
            }
        } else if (socket_error != NULL) {
            *socket_error = errno;
        }

        close(fd);
        fd = -1;
    }

    freeaddrinfo(result);
    return fd;
}

static bool send_all(int fd, const uint8_t *data, int length, int timeout_ms, int *socket_error)
{
    int sent = 0;

    while (sent < length) {
        if (!wait_for_socket(fd, true, timeout_ms, socket_error)) {
            return false;
        }

        int n = send(fd, data + sent, (size_t)(length - sent), 0);
        if (n <= 0) {
            if (socket_error != NULL) {
                *socket_error = errno;
            }
            return false;
        }
        sent += n;
    }

    return true;
}

static bool recv_all(int fd, uint8_t *data, int length, int timeout_ms, int *socket_error)
{
    int received = 0;

    while (received < length) {
        if (!wait_for_socket(fd, false, timeout_ms, socket_error)) {
            return false;
        }

        int n = recv(fd, data + received, (size_t)(length - received), 0);
        if (n <= 0) {
            if (socket_error != NULL) {
                *socket_error = errno;
            }
            return false;
        }
        received += n;
    }

    return true;
}

static int build_negotiation_request(uint8_t *dst,
                                     int dst_size,
                                     const char *username,
                                     uint32_t requested_protocols)
{
    char cookie[64];
    int cookie_len;
    int body_len;
    int tpkt_len;
    int offset;

    if (username == NULL || username[0] == '\0') {
        username = "xbox";
    }

    snprintf(cookie, sizeof(cookie), "Cookie: mstshash=%.32s\r\n", username);
    cookie_len = (int)strlen(cookie);
    body_len = 7 + cookie_len + 8;
    tpkt_len = 4 + body_len;

    if (tpkt_len > dst_size || body_len > 255) {
        return -1;
    }

    offset = 0;
    dst[offset++] = 0x03;
    dst[offset++] = 0x00;
    write_u16_be(dst + offset, (uint16_t)tpkt_len);
    offset += 2;

    dst[offset++] = (uint8_t)(body_len - 1);
    dst[offset++] = X224_TPDU_CONNECTION_REQUEST;
    write_u16_be(dst + offset, 0);
    offset += 2;
    write_u16_be(dst + offset, 0);
    offset += 2;
    dst[offset++] = 0;

    memcpy(dst + offset, cookie, (size_t)cookie_len);
    offset += cookie_len;

    dst[offset++] = RDP_NEG_REQ;
    dst[offset++] = 0;
    write_u16_le(dst + offset, 8);
    offset += 2;
    write_u32_le(dst + offset, requested_protocols);
    offset += 4;

    return offset;
}

static XbRdpProbeStatus parse_negotiation_response(const uint8_t *packet,
                                                   int packet_len,
                                                   XbRdpProbeResult *result)
{
    int x224_offset = 4;
    int x224_li;
    int user_data_offset;
    uint8_t negotiation_type;
    uint16_t negotiation_length;

    if (packet_len < 11 || packet[0] != 0x03 || packet[1] != 0x00) {
        return XBRDP_PROBE_BAD_TPKT;
    }

    if (result != NULL) {
        result->tpkt_length = read_u16_be(packet + 2);
    }

    x224_li = packet[x224_offset];
    if (x224_li < 6 || x224_offset + 1 + x224_li > packet_len) {
        return XBRDP_PROBE_BAD_X224;
    }

    if (result != NULL) {
        result->x224_type = packet[x224_offset + 1];
    }

    if (packet[x224_offset + 1] == X224_TPDU_DISCONNECT_REQUEST) {
        return XBRDP_PROBE_BAD_X224;
    }

    if (packet[x224_offset + 1] != X224_TPDU_CONNECTION_CONFIRM) {
        return XBRDP_PROBE_BAD_X224;
    }

    user_data_offset = x224_offset + 7;
    if (user_data_offset > packet_len || user_data_offset > x224_offset + 1 + x224_li) {
        return XBRDP_PROBE_BAD_X224;
    }

    if (packet_len - user_data_offset < 8) {
        if (result != NULL) {
            result->selected_protocol = XBRDP_PROTOCOL_RDP;
        }
        return XBRDP_PROBE_OK;
    }

    negotiation_type = packet[user_data_offset];
    negotiation_length = read_u16_le(packet + user_data_offset + 2);
    if (negotiation_length < 8 || user_data_offset + negotiation_length > packet_len) {
        return XBRDP_PROBE_BAD_X224;
    }

    if (negotiation_type == RDP_NEG_RSP) {
        if (result != NULL) {
            result->selected_protocol = read_u32_le(packet + user_data_offset + 4);
        }
        return XBRDP_PROBE_OK;
    }

    if (negotiation_type == RDP_NEG_FAILURE) {
        if (result != NULL) {
            result->failure_code = read_u32_le(packet + user_data_offset + 4);
        }
        return XBRDP_PROBE_NEGOTIATION_FAILURE;
    }

    return XBRDP_PROBE_BAD_X224;
}

XbRdpProbeStatus XbRdp_NegotiationProbe(const char *host,
                                        int port,
                                        const char *username,
                                        uint32_t requested_protocols,
                                        int connect_timeout_ms,
                                        int io_timeout_ms,
                                        XbRdpProbeResult *result)
{
    uint8_t request[128];
    uint8_t header[4];
    uint8_t response[512];
    int request_len;
    int response_len;
    int fd;
    XbRdpProbeStatus status;

    XbRdpProbeResult_Init(result);
    if (result != NULL) {
        result->requested_protocols = requested_protocols;
    }

    fd = connect_tcp(host, port, connect_timeout_ms, result ? &result->socket_error : NULL);
    if (fd < 0) {
        status = XBRDP_PROBE_CONNECT_FAILED;
        goto done;
    }

    request_len = build_negotiation_request(request, sizeof(request), username, requested_protocols);
    if (request_len <= 0 || !send_all(fd, request, request_len, io_timeout_ms, result ? &result->socket_error : NULL)) {
        status = XBRDP_PROBE_SEND_FAILED;
        goto done_close;
    }

    if (!recv_all(fd, header, sizeof(header), io_timeout_ms, result ? &result->socket_error : NULL)) {
        status = XBRDP_PROBE_RECV_FAILED;
        goto done_close;
    }

    response_len = read_u16_be(header + 2);
    if (header[0] != 0x03 || header[1] != 0x00 || response_len < 4 || response_len > (int)sizeof(response)) {
        status = XBRDP_PROBE_BAD_TPKT;
        goto done_close;
    }

    memcpy(response, header, sizeof(header));
    if (!recv_all(fd, response + 4, response_len - 4, io_timeout_ms, result ? &result->socket_error : NULL)) {
        status = XBRDP_PROBE_RECV_FAILED;
        goto done_close;
    }

    status = parse_negotiation_response(response, response_len, result);

done_close:
    close(fd);

done:
    if (result != NULL) {
        result->status = status;
    }
    return status;
}

const char *XbRdpProbeStatus_Name(XbRdpProbeStatus status)
{
    switch (status) {
        case XBRDP_PROBE_OK:
            return "ok";
        case XBRDP_PROBE_CONNECT_FAILED:
            return "connect failed";
        case XBRDP_PROBE_SEND_FAILED:
            return "send failed";
        case XBRDP_PROBE_RECV_FAILED:
            return "receive failed";
        case XBRDP_PROBE_BAD_TPKT:
            return "bad TPKT";
        case XBRDP_PROBE_BAD_X224:
            return "bad X.224";
        case XBRDP_PROBE_NEGOTIATION_FAILURE:
            return "negotiation failure";
        case XBRDP_PROBE_NO_NEGOTIATION_DATA:
            return "no negotiation data";
        default:
            return "unknown";
    }
}

const char *XbRdpProtocol_Name(uint32_t protocol)
{
    switch (protocol) {
        case XBRDP_PROTOCOL_RDP:
            return "standard RDP";
        case XBRDP_PROTOCOL_SSL:
            return "TLS";
        case XBRDP_PROTOCOL_HYBRID:
            return "CredSSP/NLA";
        case XBRDP_PROTOCOL_HYBRID_EX:
            return "CredSSP/NLA extended";
        default:
            return "mixed/unknown";
    }
}

const char *XbRdpFailure_Name(uint32_t failure_code)
{
    switch (failure_code) {
        case RDP_NEG_FAILURE_SSL_REQUIRED_BY_SERVER:
            return "TLS required by server";
        case RDP_NEG_FAILURE_SSL_NOT_ALLOWED_BY_SERVER:
            return "TLS not allowed by server";
        case RDP_NEG_FAILURE_SSL_CERT_NOT_ON_SERVER:
            return "TLS certificate missing on server";
        case RDP_NEG_FAILURE_INCONSISTENT_FLAGS:
            return "inconsistent negotiation flags";
        case RDP_NEG_FAILURE_HYBRID_REQUIRED_BY_SERVER:
            return "CredSSP/NLA required by server";
        case RDP_NEG_FAILURE_SSL_WITH_USER_AUTH_REQUIRED:
            return "TLS with user auth required";
        default:
            return "unknown failure";
    }
}
