#include "rdp_tls.h"

#include <bearssl.h>
#include <errno.h>
#include <lwip/netdb.h>
#include <lwip/sockets.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <windows.h>

#include "rdp_config.h"

enum {
    X224_TPDU_CONNECTION_REQUEST = 0xE0u,
    X224_TPDU_CONNECTION_CONFIRM = 0xD0u,
    X224_TPDU_DISCONNECT_REQUEST = 0x80u,
    RDP_NEG_REQ = 0x01u,
    RDP_NEG_RSP = 0x02u,
    RDP_NEG_FAILURE = 0x03u,
    TLS_RESPONSE_MAX = 2048,
    TLS_LIVE_RESPONSE_MAX = 32768
};

typedef struct XbRdpNoAnchorContext {
    const br_x509_class *vtable;
    const br_x509_class **inner;
} XbRdpNoAnchorContext;

typedef struct XbRdpIoContext {
    int fd;
    int timeout_ms;
    int socket_error;
} XbRdpIoContext;

typedef struct XbRdpTlsContext {
    br_ssl_client_context client;
    br_x509_minimal_context x509;
    XbRdpNoAnchorContext no_anchor;
    unsigned char io_buffer[BR_SSL_BUFSIZE_BIDI];
    br_sslio_context ssl_io;
    XbRdpIoContext low_io;
} XbRdpTlsContext;

struct XbRdpSession {
    int fd;
    int io_timeout_ms;
    uint16_t initiator;
    uint16_t io_channel;
    uint32_t share_id;
    uint32_t *framebuffer;
    int framebuffer_width;
    int framebuffer_height;
    int desktop_width;
    int desktop_height;
    int desktop_depth;
    XbRdpTlsContext *tls;
};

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

static void store_pointer_cache_image(XbRdpTlsMcsResult *result,
                                      const XbRdpPointerImage *image)
{
    uint16_t index;

    if (result == NULL || image == NULL || !image->valid ||
        result->pointer_cache == NULL || result->pointer_cache_count <= 0) {
        return;
    }

    index = image->cache_index;
    if (index >= (uint16_t)result->pointer_cache_count) {
        return;
    }

    if (!result->pointer_cache[index].valid) {
        ++result->pointer_cache_valid_count;
    }
    result->pointer_cache[index] = *image;
    ++result->pointer_shape_count;
}

static bool activate_pointer_cache_image(XbRdpTlsMcsResult *result,
                                         uint16_t cache_index)
{
    if (result == NULL || result->active_pointer == NULL ||
        result->pointer_cache == NULL ||
        cache_index >= (uint16_t)result->pointer_cache_count ||
        !result->pointer_cache[cache_index].valid) {
        return false;
    }

    *result->active_pointer = result->pointer_cache[cache_index];
    result->active_pointer->visible = 1;
    return true;
}

static void no_anchor_start_chain(const br_x509_class **ctx, const char *server_name)
{
    XbRdpNoAnchorContext *wrapper = (XbRdpNoAnchorContext *)ctx;
    (*wrapper->inner)->start_chain(wrapper->inner, server_name);
}

static void no_anchor_start_cert(const br_x509_class **ctx, uint32_t length)
{
    XbRdpNoAnchorContext *wrapper = (XbRdpNoAnchorContext *)ctx;
    (*wrapper->inner)->start_cert(wrapper->inner, length);
}

static void no_anchor_append(const br_x509_class **ctx, const unsigned char *buf, size_t len)
{
    XbRdpNoAnchorContext *wrapper = (XbRdpNoAnchorContext *)ctx;
    (*wrapper->inner)->append(wrapper->inner, buf, len);
}

static void no_anchor_end_cert(const br_x509_class **ctx)
{
    XbRdpNoAnchorContext *wrapper = (XbRdpNoAnchorContext *)ctx;
    (*wrapper->inner)->end_cert(wrapper->inner);
}

static unsigned no_anchor_end_chain(const br_x509_class **ctx)
{
    XbRdpNoAnchorContext *wrapper = (XbRdpNoAnchorContext *)ctx;
    unsigned result = (*wrapper->inner)->end_chain(wrapper->inner);

    if (result == BR_ERR_X509_NOT_TRUSTED) {
        result = 0;
    }
    return result;
}

static const br_x509_pkey *no_anchor_get_pkey(const br_x509_class *const *ctx,
                                              unsigned *usages)
{
    XbRdpNoAnchorContext *wrapper = (XbRdpNoAnchorContext *)ctx;
    return (*wrapper->inner)->get_pkey(wrapper->inner, usages);
}

static const br_x509_class no_anchor_vtable = {
    sizeof(XbRdpNoAnchorContext),
    no_anchor_start_chain,
    no_anchor_start_cert,
    no_anchor_append,
    no_anchor_end_cert,
    no_anchor_end_chain,
    no_anchor_get_pkey
};

static void no_anchor_init(XbRdpNoAnchorContext *wrapper, const br_x509_class **inner)
{
    wrapper->vtable = &no_anchor_vtable;
    wrapper->inner = inner;
}

void XbRdpTlsMcsResult_Init(XbRdpTlsMcsResult *result)
{
    int i;

    if (result == NULL) {
        return;
    }

    memset(result, 0, sizeof(*result));
    result->status = XBRDP_TLS_CONNECT_FAILED;
    XbRdpProbeResult_Init(&result->negotiation);
    XbRdpMcsResult_Init(&result->mcs);
    XbRdpMcsJoinResult_Init(&result->attach);
    XbRdpServerPduInfo_Init(&result->license_response);
    XbRdpServerPduInfo_Init(&result->demand_active);
    XbRdpServerPduInfo_Init(&result->server_response);
    for (i = 0; i < XBRDP_TLS_MAX_JOIN_CHANNELS; ++i) {
        XbRdpMcsJoinResult_Init(&result->joins[i]);
    }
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

static int connect_tcp(const char *host, int port, int timeout_ms, int *socket_error)
{
    struct addrinfo hints;
    struct addrinfo *addresses = NULL;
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
    if (getaddrinfo(host, port_text, &hints, &addresses) != 0) {
        if (socket_error != NULL) {
            *socket_error = errno;
        }
        return -1;
    }

    for (addr = addresses; addr != NULL; addr = addr->ai_next) {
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

    freeaddrinfo(addresses);
    return fd;
}

static bool send_all(int fd, const uint8_t *data, int length, int timeout_ms, int *socket_error)
{
    int sent = 0;

    while (sent < length) {
        int n;

        if (!wait_for_socket(fd, true, timeout_ms, socket_error)) {
            return false;
        }

        n = send(fd, data + sent, (size_t)(length - sent), 0);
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
        int n;

        if (!wait_for_socket(fd, false, timeout_ms, socket_error)) {
            return false;
        }

        n = recv(fd, data + received, (size_t)(length - received), 0);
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

static int low_read(void *read_context, unsigned char *data, size_t len)
{
    XbRdpIoContext *io = (XbRdpIoContext *)read_context;
    int n;

    if (!wait_for_socket(io->fd, false, io->timeout_ms, &io->socket_error)) {
        return -1;
    }

    n = recv(io->fd, data, len, 0);
    if (n < 0) {
        io->socket_error = errno;
        return -1;
    }
    if (n == 0) {
        io->socket_error = 0;
        return -1;
    }
    return n;
}

static int low_write(void *write_context, const unsigned char *data, size_t len)
{
    XbRdpIoContext *io = (XbRdpIoContext *)write_context;
    int n;

    if (!wait_for_socket(io->fd, true, io->timeout_ms, &io->socket_error)) {
        return -1;
    }

    n = send(io->fd, data, len, 0);
    if (n <= 0) {
        io->socket_error = errno;
        return -1;
    }
    return n;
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

    if (packet[x224_offset + 1] == X224_TPDU_DISCONNECT_REQUEST ||
        packet[x224_offset + 1] != X224_TPDU_CONNECTION_CONFIRM) {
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

static XbRdpProbeStatus negotiate_tls(int fd,
                                      const char *username,
                                      int io_timeout_ms,
                                      XbRdpProbeResult *result)
{
    uint8_t request[128];
    uint8_t header[4];
    uint8_t response[512];
    int request_len;
    int response_len;
    XbRdpProbeStatus status;

    XbRdpProbeResult_Init(result);
    if (result != NULL) {
        result->requested_protocols = XBRDP_PROTOCOL_SSL;
    }

    request_len = build_negotiation_request(request, sizeof(request), username, XBRDP_PROTOCOL_SSL);
    if (request_len <= 0 || !send_all(fd, request, request_len, io_timeout_ms,
                                      result ? &result->socket_error : NULL)) {
        status = XBRDP_PROBE_SEND_FAILED;
        goto done;
    }

    if (!recv_all(fd, header, sizeof(header), io_timeout_ms,
                  result ? &result->socket_error : NULL)) {
        status = XBRDP_PROBE_RECV_FAILED;
        goto done;
    }

    response_len = read_u16_be(header + 2);
    if (header[0] != 0x03 || header[1] != 0x00 ||
        response_len < 4 || response_len > (int)sizeof(response)) {
        status = XBRDP_PROBE_BAD_TPKT;
        goto done;
    }

    memcpy(response, header, sizeof(header));
    if (!recv_all(fd, response + 4, response_len - 4, io_timeout_ms,
                  result ? &result->socket_error : NULL)) {
        status = XBRDP_PROBE_RECV_FAILED;
        goto done;
    }

    status = parse_negotiation_response(response, response_len, result);

done:
    if (result != NULL) {
        result->status = status;
    }
    return status;
}

static void inject_bringup_entropy(XbRdpTlsContext *tls, int fd)
{
    uint32_t seed[8];
    LARGE_INTEGER counter;

    memset(seed, 0, sizeof(seed));
    memset(&counter, 0, sizeof(counter));
    QueryPerformanceCounter(&counter);

    seed[0] = (uint32_t)GetTickCount();
    seed[1] = (uint32_t)counter.LowPart;
    seed[2] = (uint32_t)counter.HighPart;
    seed[3] = (uint32_t)(uintptr_t)tls;
    seed[4] = (uint32_t)(uintptr_t)&seed;
    seed[5] = (uint32_t)fd;
    seed[6] = (uint32_t)(uintptr_t)&counter;
    seed[7] = seed[0] ^ seed[1] ^ seed[2] ^ 0x58425244u;

    br_ssl_engine_inject_entropy(&tls->client.eng, seed, sizeof(seed));
    memset(seed, 0, sizeof(seed));
}

static bool init_tls(XbRdpTlsContext *tls, int fd, int io_timeout_ms, XbRdpTlsMcsResult *result)
{
    br_ssl_client_init_full(&tls->client, &tls->x509, NULL, 0);
    br_ssl_engine_set_versions(&tls->client.eng, BR_TLS12, BR_TLS12);

    no_anchor_init(&tls->no_anchor, &tls->x509.vtable);
    br_ssl_engine_set_x509(&tls->client.eng, &tls->no_anchor.vtable);

    inject_bringup_entropy(tls, fd);
    br_ssl_engine_set_buffer(&tls->client.eng, tls->io_buffer, sizeof(tls->io_buffer), 1);

    if (!br_ssl_client_reset(&tls->client, NULL, 0)) {
        if (result != NULL) {
            result->tls_error = br_ssl_engine_last_error(&tls->client.eng);
        }
        return false;
    }

    tls->low_io.fd = fd;
    tls->low_io.timeout_ms = io_timeout_ms;
    tls->low_io.socket_error = 0;
    br_sslio_init(&tls->ssl_io,
                  &tls->client.eng,
                  low_read,
                  &tls->low_io,
                  low_write,
                  &tls->low_io);
    return true;
}

static bool tls_write_packet(XbRdpTlsContext *tls,
                             const uint8_t *packet,
                             int packet_len,
                             XbRdpTlsMcsResult *result)
{
    if (br_sslio_write_all(&tls->ssl_io, packet, (size_t)packet_len) < 0 ||
        br_sslio_flush(&tls->ssl_io) < 0) {
        if (result != NULL) {
            result->tls_error = br_ssl_engine_last_error(&tls->client.eng);
            result->socket_error = tls->low_io.socket_error;
        }
        return false;
    }
    if (result != NULL) {
        result->tls_version = tls->client.eng.session.version;
        result->tls_cipher_suite = tls->client.eng.session.cipher_suite;
    }
    return true;
}

static size_t tls_buffered_app_len(XbRdpTlsContext *tls)
{
    size_t len = 0;
    unsigned state;

    if (tls == NULL) {
        return 0;
    }

    state = br_ssl_engine_current_state(&tls->client.eng);
    if ((state & BR_SSL_RECVAPP) == 0) {
        return 0;
    }

    (void)br_ssl_engine_recvapp_buf(&tls->client.eng, &len);
    return len;
}

static bool tls_read_tpkt(XbRdpTlsContext *tls,
                          uint8_t *packet,
                          int packet_capacity,
                          int *packet_len,
                          XbRdpTlsMcsResult *result)
{
    int response_len;

    if (br_sslio_read_all(&tls->ssl_io, packet, 4) < 0) {
        if (result != NULL) {
            result->tls_error = br_ssl_engine_last_error(&tls->client.eng);
            result->socket_error = tls->low_io.socket_error;
        }
        return false;
    }

    response_len = read_u16_be(packet + 2);
    if (packet[0] != 0x03 || packet[1] != 0x00 ||
        response_len < 4 || response_len > packet_capacity) {
        if (packet_len != NULL) {
            *packet_len = response_len;
        }
        return false;
    }

    if (br_sslio_read_all(&tls->ssl_io, packet + 4, (size_t)(response_len - 4)) < 0) {
        if (result != NULL) {
            result->tls_error = br_ssl_engine_last_error(&tls->client.eng);
            result->socket_error = tls->low_io.socket_error;
        }
        return false;
    }

    if (packet_len != NULL) {
        *packet_len = response_len;
    }
    return true;
}

static bool tls_read_rdp_packet(XbRdpTlsContext *tls,
                                uint8_t *packet,
                                int packet_capacity,
                                int *packet_len,
                                XbRdpTlsMcsResult *result)
{
    int response_len;
    int offset;

    if (packet_capacity < 4) {
        return false;
    }

    if (br_sslio_read_all(&tls->ssl_io, packet, 1) < 0) {
        if (result != NULL) {
            result->tls_error = br_ssl_engine_last_error(&tls->client.eng);
            result->socket_error = tls->low_io.socket_error;
        }
        return false;
    }

    if (packet[0] == 0x03) {
        if (br_sslio_read_all(&tls->ssl_io, packet + 1, 3) < 0) {
            if (result != NULL) {
                result->tls_error = br_ssl_engine_last_error(&tls->client.eng);
                result->socket_error = tls->low_io.socket_error;
            }
            return false;
        }

        response_len = read_u16_be(packet + 2);
        if (packet[1] != 0x00 ||
            response_len < 4 ||
            response_len > packet_capacity) {
            if (packet_len != NULL) {
                *packet_len = response_len;
            }
            return false;
        }

        if (br_sslio_read_all(&tls->ssl_io, packet + 4, (size_t)(response_len - 4)) < 0) {
            if (result != NULL) {
                result->tls_error = br_ssl_engine_last_error(&tls->client.eng);
                result->socket_error = tls->low_io.socket_error;
            }
            return false;
        }

        if (packet_len != NULL) {
            *packet_len = response_len;
        }
        return true;
    }

    if (br_sslio_read_all(&tls->ssl_io, packet + 1, 1) < 0) {
        if (result != NULL) {
            result->tls_error = br_ssl_engine_last_error(&tls->client.eng);
            result->socket_error = tls->low_io.socket_error;
        }
        return false;
    }

    response_len = packet[1];
    offset = 2;
    if ((response_len & 0x80) != 0) {
        if (br_sslio_read_all(&tls->ssl_io, packet + 2, 1) < 0) {
            if (result != NULL) {
                result->tls_error = br_ssl_engine_last_error(&tls->client.eng);
                result->socket_error = tls->low_io.socket_error;
            }
            return false;
        }
        response_len = ((response_len & 0x7F) << 8) | packet[2];
        offset = 3;
    }

    if (response_len < offset || response_len > packet_capacity) {
        if (packet_len != NULL) {
            *packet_len = response_len;
        }
        return false;
    }

    if (br_sslio_read_all(&tls->ssl_io, packet + offset, (size_t)(response_len - offset)) < 0) {
        if (result != NULL) {
            result->tls_error = br_ssl_engine_last_error(&tls->client.eng);
            result->socket_error = tls->low_io.socket_error;
        }
        return false;
    }

    if (packet_len != NULL) {
        *packet_len = response_len;
    }
    return true;
}

static void add_join_channel(uint16_t *channels, uint16_t *count, uint16_t channel_id)
{
    uint16_t i;

    if (channel_id == 0 || *count >= XBRDP_TLS_MAX_JOIN_CHANNELS) {
        return;
    }

    for (i = 0; i < *count; ++i) {
        if (channels[i] == channel_id) {
            return;
        }
    }

    channels[*count] = channel_id;
    ++(*count);
}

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
                                 XbRdpTlsMcsResult *result)
{
    XbRdpTlsContext *tls = NULL;
    XbRdpSession *new_session = NULL;
    uint8_t request[1024];
    uint8_t response[TLS_RESPONSE_MAX];
    int response_len;
    int request_len;
    int fd = -1;
    XbRdpTlsStatus status = XBRDP_TLS_CONNECT_FAILED;
    XbRdpProbeStatus negotiation_status;
    XbRdpMcsStatus mcs_status;
    uint16_t join_channels[XBRDP_TLS_MAX_JOIN_CHANNELS];
    uint16_t join_count = 0;
    uint16_t i;
    uint16_t server_pdu_reads;
    uint32_t share_id = 0;
    XbRdpPointerImage *active_pointer = result != NULL ? result->active_pointer : NULL;
    XbRdpPointerImage *pointer_cache = result != NULL ? result->pointer_cache : NULL;
    int pointer_cache_count = result != NULL ? result->pointer_cache_count : 0;

    if (desktop_width <= 0) {
        desktop_width = XBRDP_MCS_DEFAULT_WIDTH;
    }
    if (desktop_height <= 0) {
        desktop_height = XBRDP_MCS_DEFAULT_HEIGHT;
    }
    if (desktop_depth <= 0) {
        desktop_depth = XBRDP_MCS_DEFAULT_DEPTH;
    }

    if (session != NULL) {
        *session = NULL;
    }
    XbRdpTlsMcsResult_Init(result);
    if (result != NULL) {
        result->active_pointer = active_pointer;
        result->pointer_cache = pointer_cache;
        result->pointer_cache_count = pointer_cache_count;
    }
    if (result == NULL || session == NULL) {
        return XBRDP_TLS_INIT_FAILED;
    }

    tls = (XbRdpTlsContext *)calloc(1, sizeof(*tls));
    if (tls == NULL) {
        status = XBRDP_TLS_INIT_FAILED;
        goto done;
    }

    fd = connect_tcp(host, port, connect_timeout_ms, result ? &result->socket_error : NULL);
    if (fd < 0) {
        status = XBRDP_TLS_CONNECT_FAILED;
        goto done;
    }

    negotiation_status = negotiate_tls(fd, username, io_timeout_ms,
                                       result ? &result->negotiation : NULL);
    if (negotiation_status != XBRDP_PROBE_OK) {
        status = XBRDP_TLS_NEGOTIATION_FAILED;
        goto done;
    }

    if (result != NULL && result->negotiation.selected_protocol != XBRDP_PROTOCOL_SSL) {
        status = XBRDP_TLS_UNEXPECTED_PROTOCOL;
        goto done;
    }

    request_len = XbRdp_BuildMcsConnectInitial(request,
                                               sizeof(request),
                                               desktop_width,
                                               desktop_height,
                                               desktop_depth,
                                               XBRDP_PROTOCOL_SSL,
                                               "XBOXRDP");
    if (result != NULL) {
        result->mcs_request_len = request_len;
    }
    if (request_len <= 0) {
        status = XBRDP_TLS_MCS_BUILD_FAILED;
        goto done;
    }

    if (!init_tls(tls, fd, io_timeout_ms, result)) {
        status = XBRDP_TLS_INIT_FAILED;
        goto done;
    }

    if (!tls_write_packet(tls, request, request_len, result)) {
        status = XBRDP_TLS_WRITE_FAILED;
        goto done;
    }

    if (!tls_read_tpkt(tls, response, sizeof(response), &response_len, result)) {
        if (result != NULL) {
            result->mcs_response_len = response_len;
        }
        status = result && result->tls_error ? XBRDP_TLS_READ_FAILED : XBRDP_TLS_RESPONSE_TOO_LARGE;
        goto done;
    }

    if (result != NULL) {
        result->mcs_response_len = response_len;
        result->tls_version = tls->client.eng.session.version;
        result->tls_cipher_suite = tls->client.eng.session.cipher_suite;
    }

    mcs_status = XbRdp_ParseMcsConnectResponse(response, response_len,
                                              result ? &result->mcs : NULL);
    if (mcs_status != XBRDP_MCS_OK) {
        status = XBRDP_TLS_MCS_PARSE_FAILED;
        goto done;
    }

    request_len = XbRdp_BuildMcsErectDomainRequest(request, sizeof(request));
    if (request_len <= 0) {
        status = XBRDP_TLS_MCS_BUILD_FAILED;
        goto done;
    }
    if (!tls_write_packet(tls, request, request_len, result)) {
        status = XBRDP_TLS_WRITE_FAILED;
        goto done;
    }

    request_len = XbRdp_BuildMcsAttachUserRequest(request, sizeof(request));
    if (request_len <= 0) {
        status = XBRDP_TLS_MCS_BUILD_FAILED;
        goto done;
    }
    if (!tls_write_packet(tls, request, request_len, result)) {
        status = XBRDP_TLS_WRITE_FAILED;
        goto done;
    }
    if (!tls_read_tpkt(tls, response, sizeof(response), &response_len, result)) {
        status = result && result->tls_error ? XBRDP_TLS_READ_FAILED : XBRDP_TLS_RESPONSE_TOO_LARGE;
        goto done;
    }

    mcs_status = XbRdp_ParseMcsAttachUserConfirm(response, response_len,
                                                result ? &result->attach : NULL);
    if (mcs_status != XBRDP_MCS_OK) {
        status = XBRDP_TLS_ATTACH_FAILED;
        goto done;
    }

    memset(join_channels, 0, sizeof(join_channels));
    add_join_channel(join_channels, &join_count, result ? result->attach.user_channel_id : 0);
    add_join_channel(join_channels, &join_count, result ? result->mcs.io_channel_id : 0);
    if (result != NULL) {
        for (i = 0; i < result->mcs.channel_count; ++i) {
            add_join_channel(join_channels, &join_count, result->mcs.channel_ids[i]);
        }
        result->join_count = join_count;
    }

    for (i = 0; i < join_count; ++i) {
        request_len = XbRdp_BuildMcsChannelJoinRequest(request,
                                                       sizeof(request),
                                                       result->attach.user_channel_id,
                                                       join_channels[i]);
        if (request_len <= 0) {
            status = XBRDP_TLS_MCS_BUILD_FAILED;
            goto done;
        }
        if (!tls_write_packet(tls, request, request_len, result)) {
            status = XBRDP_TLS_WRITE_FAILED;
            goto done;
        }
        if (!tls_read_tpkt(tls, response, sizeof(response), &response_len, result)) {
            status = result && result->tls_error ? XBRDP_TLS_READ_FAILED : XBRDP_TLS_RESPONSE_TOO_LARGE;
            goto done;
        }
        mcs_status = XbRdp_ParseMcsChannelJoinConfirm(response,
                                                     response_len,
                                                     join_channels[i],
                                                     result ? &result->joins[i] : NULL);
        if (mcs_status != XBRDP_MCS_OK) {
            status = XBRDP_TLS_CHANNEL_JOIN_FAILED;
            goto done;
        }
        if (result != NULL) {
            result->joined_channels[i] = join_channels[i];
        }
    }

    request_len = XbRdp_BuildClientInfoPdu(request,
                                           sizeof(request),
                                           result->attach.user_channel_id,
                                           result->mcs.io_channel_id,
                                           domain,
                                           username,
                                           password);
    if (result != NULL) {
        result->client_info_len = request_len;
    }
    if (request_len <= 0) {
        status = XBRDP_TLS_CLIENT_INFO_FAILED;
        goto done;
    }
    if (!tls_write_packet(tls, request, request_len, result)) {
        status = XBRDP_TLS_WRITE_FAILED;
        goto done;
    }

    for (server_pdu_reads = 0; server_pdu_reads < 4; ++server_pdu_reads) {
        XbRdpServerPduInfo parsed;
        XbRdpServerPduKind kind;

        if (!tls_read_tpkt(tls, response, sizeof(response), &response_len, result)) {
            status = result && result->tls_error ? XBRDP_TLS_READ_FAILED : XBRDP_TLS_RESPONSE_TOO_LARGE;
            goto done;
        }

        XbRdpServerPduInfo_Init(&parsed);
        kind = XbRdp_ClassifyServerPdu(response, response_len, &parsed);
        if (kind == XBRDP_SERVER_PDU_UNKNOWN) {
            if (result != NULL) {
                result->server_response = parsed;
                result->server_response_len = response_len;
            }
            status = XBRDP_TLS_SERVER_RESPONSE_FAILED;
            goto done;
        }

        if (kind == XBRDP_SERVER_PDU_LICENSE) {
            if (result != NULL) {
                result->license_response = parsed;
                result->license_response_len = response_len;
            }
            if (!XbRdp_ServerPduIsValidClientLicense(&parsed)) {
                if (result != NULL) {
                    result->server_response = parsed;
                    result->server_response_len = response_len;
                }
                status = XBRDP_TLS_SERVER_RESPONSE_FAILED;
                goto done;
            }
            continue;
        }

        if (result != NULL) {
            result->server_response = parsed;
            result->server_response_len = response_len;
            if (kind == XBRDP_SERVER_PDU_DEMAND_ACTIVE) {
                result->demand_active = parsed;
                result->demand_active_len = response_len;
            }
        }
        break;
    }

    if (result != NULL && result->server_response.kind == XBRDP_SERVER_PDU_UNKNOWN) {
        status = XBRDP_TLS_SERVER_RESPONSE_FAILED;
        goto done;
    }
    if (result->server_response.kind != XBRDP_SERVER_PDU_DEMAND_ACTIVE ||
        result->server_response.share_id == 0) {
        status = XBRDP_TLS_SERVER_RESPONSE_FAILED;
        goto done;
    }

    share_id = result->server_response.share_id;

    request_len = XbRdp_BuildConfirmActivePdu(request,
                                              sizeof(request),
                                              result->attach.user_channel_id,
                                              result->mcs.io_channel_id,
                                              share_id,
                                              desktop_width,
                                              desktop_height,
                                              desktop_depth);
    if (result != NULL) {
        result->confirm_active_len = request_len;
    }
    if (request_len <= 0 || !tls_write_packet(tls, request, request_len, result)) {
        status = request_len <= 0 ? XBRDP_TLS_CLIENT_INFO_FAILED : XBRDP_TLS_WRITE_FAILED;
        goto done;
    }

    request_len = XbRdp_BuildSynchronizePdu(request,
                                            sizeof(request),
                                            result->attach.user_channel_id,
                                            result->mcs.io_channel_id,
                                            share_id);
    if (request_len <= 0 || !tls_write_packet(tls, request, request_len, result)) {
        status = request_len <= 0 ? XBRDP_TLS_ACTIVATION_FAILED : XBRDP_TLS_WRITE_FAILED;
        goto done;
    }

    request_len = XbRdp_BuildControlPdu(request,
                                        sizeof(request),
                                        result->attach.user_channel_id,
                                        result->mcs.io_channel_id,
                                        share_id,
                                        4);
    if (request_len <= 0 || !tls_write_packet(tls, request, request_len, result)) {
        status = request_len <= 0 ? XBRDP_TLS_ACTIVATION_FAILED : XBRDP_TLS_WRITE_FAILED;
        goto done;
    }

    request_len = XbRdp_BuildControlPdu(request,
                                        sizeof(request),
                                        result->attach.user_channel_id,
                                        result->mcs.io_channel_id,
                                        share_id,
                                        1);
    if (request_len <= 0 || !tls_write_packet(tls, request, request_len, result)) {
        status = request_len <= 0 ? XBRDP_TLS_ACTIVATION_FAILED : XBRDP_TLS_WRITE_FAILED;
        goto done;
    }

    for (server_pdu_reads = 0; server_pdu_reads < 3; ++server_pdu_reads) {
        if (!tls_read_tpkt(tls, response, sizeof(response), &response_len, result)) {
            status = result && result->tls_error ? XBRDP_TLS_READ_FAILED : XBRDP_TLS_RESPONSE_TOO_LARGE;
            goto done;
        }
        if (XbRdp_ClassifyServerPdu(response,
                                    response_len,
                                    result ? &result->server_response : NULL) == XBRDP_SERVER_PDU_UNKNOWN) {
            if (result != NULL) {
                result->server_response_len = response_len;
            }
            status = XBRDP_TLS_ACTIVATION_FAILED;
            goto done;
        }
        if (result != NULL) {
            result->server_response_len = response_len;
            result->activation_response_count = server_pdu_reads + 1;
        }
    }

    request_len = XbRdp_BuildInputSynchronizePdu(request,
                                                 sizeof(request),
                                                 result->attach.user_channel_id,
                                                 result->mcs.io_channel_id,
                                                 share_id,
                                                 0);
    if (request_len <= 0 || !tls_write_packet(tls, request, request_len, result)) {
        status = request_len <= 0 ? XBRDP_TLS_ACTIVATION_FAILED : XBRDP_TLS_WRITE_FAILED;
        goto done;
    }

    request_len = XbRdp_BuildPersistentKeyListPdu(request,
                                                  sizeof(request),
                                                  result->attach.user_channel_id,
                                                  result->mcs.io_channel_id,
                                                  share_id);
    if (request_len <= 0 || !tls_write_packet(tls, request, request_len, result)) {
        status = request_len <= 0 ? XBRDP_TLS_ACTIVATION_FAILED : XBRDP_TLS_WRITE_FAILED;
        goto done;
    }

    request_len = XbRdp_BuildFontListPdu(request,
                                         sizeof(request),
                                         result->attach.user_channel_id,
                                         result->mcs.io_channel_id,
                                         share_id,
                                         3);
    if (request_len <= 0 || !tls_write_packet(tls, request, request_len, result)) {
        status = request_len <= 0 ? XBRDP_TLS_ACTIVATION_FAILED : XBRDP_TLS_WRITE_FAILED;
        goto done;
    }

    if (!tls_read_tpkt(tls, response, sizeof(response), &response_len, result)) {
        status = result && result->tls_error ? XBRDP_TLS_READ_FAILED : XBRDP_TLS_RESPONSE_TOO_LARGE;
        goto done;
    }
    if (XbRdp_ClassifyServerPdu(response,
                                response_len,
                                result ? &result->server_response : NULL) == XBRDP_SERVER_PDU_UNKNOWN) {
        if (result != NULL) {
            result->server_response_len = response_len;
        }
        status = XBRDP_TLS_ACTIVATION_FAILED;
        goto done;
    }
    if (result != NULL) {
        result->server_response_len = response_len;
        result->activation_response_count = 4;
    }

    new_session = (XbRdpSession *)calloc(1, sizeof(*new_session));
    if (new_session == NULL) {
        status = XBRDP_TLS_INIT_FAILED;
        goto done;
    }
    new_session->fd = fd;
    new_session->io_timeout_ms = io_timeout_ms;
    new_session->initiator = result->attach.user_channel_id;
    new_session->io_channel = result->mcs.io_channel_id;
    new_session->share_id = share_id;
    new_session->desktop_width = desktop_width;
    new_session->desktop_height = desktop_height;
    new_session->desktop_depth = desktop_depth;
    new_session->tls = tls;
    fd = -1;
    tls = NULL;
    *session = new_session;
    new_session = NULL;

    status = XBRDP_TLS_OK;

done:
    free(new_session);
    if (fd >= 0) {
        close(fd);
    }
    free(tls);

    if (result != NULL) {
        result->status = status;
    }
    return status;
}

void XbRdp_SessionClose(XbRdpSession *session)
{
    if (session == NULL) {
        return;
    }
    if (session->fd >= 0) {
        close(session->fd);
    }
    free(session->tls);
    free(session);
}

void XbRdp_SessionSetFramebuffer(XbRdpSession *session,
                                 uint32_t *framebuffer,
                                 int width,
                                 int height)
{
    if (session == NULL) {
        return;
    }

    session->framebuffer = framebuffer;
    session->framebuffer_width = width;
    session->framebuffer_height = height;
}

XbRdpTlsStatus XbRdp_SessionRequestRefresh(XbRdpSession *session,
                                           XbRdpTlsMcsResult *result)
{
    uint8_t request[128];
    int request_len;

    if (session == NULL || session->tls == NULL) {
        return XBRDP_TLS_CONNECT_FAILED;
    }

    request_len = XbRdp_BuildSuppressOutputPdu(request,
                                               sizeof(request),
                                               session->initiator,
                                               session->io_channel,
                                               session->share_id);
    if (request_len <= 0) {
        if (result != NULL) {
            result->status = XBRDP_TLS_ACTIVATION_FAILED;
        }
        return XBRDP_TLS_ACTIVATION_FAILED;
    }

    if (!tls_write_packet(session->tls, request, request_len, result)) {
        if (result != NULL) {
            result->status = XBRDP_TLS_WRITE_FAILED;
        }
        return XBRDP_TLS_WRITE_FAILED;
    }

    request_len = XbRdp_BuildClientWindowStatusPdu(request,
                                                   sizeof(request),
                                                   session->initiator,
                                                   session->io_channel,
                                                   session->share_id,
                                                   session->desktop_width,
                                                   session->desktop_height);
    if (request_len <= 0) {
        if (result != NULL) {
            result->status = XBRDP_TLS_ACTIVATION_FAILED;
        }
        return XBRDP_TLS_ACTIVATION_FAILED;
    }

    if (!tls_write_packet(session->tls, request, request_len, result)) {
        if (result != NULL) {
            result->status = XBRDP_TLS_WRITE_FAILED;
        }
        return XBRDP_TLS_WRITE_FAILED;
    }

    request_len = XbRdp_BuildRefreshRectPdu(request,
                                            sizeof(request),
                                            session->initiator,
                                            session->io_channel,
                                            session->share_id,
                                            session->desktop_width,
                                            session->desktop_height);
    if (request_len <= 0) {
        if (result != NULL) {
            result->status = XBRDP_TLS_ACTIVATION_FAILED;
        }
        return XBRDP_TLS_ACTIVATION_FAILED;
    }

    if (!tls_write_packet(session->tls, request, request_len, result)) {
        if (result != NULL) {
            result->status = XBRDP_TLS_WRITE_FAILED;
        }
        return XBRDP_TLS_WRITE_FAILED;
    }

    if (result != NULL) {
        result->status = XBRDP_TLS_OK;
    }
    return XBRDP_TLS_OK;
}

XbRdpTlsStatus XbRdp_SessionSendPointerEvent(XbRdpSession *session,
                                             uint16_t pointer_flags,
                                             uint16_t x,
                                             uint16_t y,
                                             XbRdpTlsMcsResult *result)
{
    uint8_t request[128];
    int request_len;

    if (session == NULL || session->tls == NULL) {
        return XBRDP_TLS_CONNECT_FAILED;
    }

    request_len = XbRdp_BuildPointerEventPdu(request,
                                             sizeof(request),
                                             session->initiator,
                                             session->io_channel,
                                             session->share_id,
                                             pointer_flags,
                                             x,
                                             y);
    if (request_len <= 0) {
        if (result != NULL) {
            result->status = XBRDP_TLS_ACTIVATION_FAILED;
        }
        return XBRDP_TLS_ACTIVATION_FAILED;
    }

    if (!tls_write_packet(session->tls, request, request_len, result)) {
        if (result != NULL) {
            result->status = XBRDP_TLS_WRITE_FAILED;
        }
        return XBRDP_TLS_WRITE_FAILED;
    }

    if (result != NULL) {
        ++result->input_event_count;
        result->status = XBRDP_TLS_OK;
    }
    return XBRDP_TLS_OK;
}

XbRdpTlsStatus XbRdp_SessionSendKeyboardEvent(XbRdpSession *session,
                                              uint16_t keyboard_flags,
                                              uint16_t key_code,
                                              XbRdpTlsMcsResult *result)
{
    uint8_t request[128];
    int request_len;

    if (session == NULL || session->tls == NULL) {
        return XBRDP_TLS_CONNECT_FAILED;
    }

    request_len = XbRdp_BuildKeyboardEventPdu(request,
                                              sizeof(request),
                                              session->initiator,
                                              session->io_channel,
                                              session->share_id,
                                              keyboard_flags,
                                              key_code);
    if (request_len <= 0) {
        if (result != NULL) {
            result->status = XBRDP_TLS_ACTIVATION_FAILED;
        }
        return XBRDP_TLS_ACTIVATION_FAILED;
    }

    if (!tls_write_packet(session->tls, request, request_len, result)) {
        if (result != NULL) {
            result->status = XBRDP_TLS_WRITE_FAILED;
        }
        return XBRDP_TLS_WRITE_FAILED;
    }

    if (result != NULL) {
        ++result->input_event_count;
        result->status = XBRDP_TLS_OK;
    }
    return XBRDP_TLS_OK;
}

XbRdpTlsStatus XbRdp_SessionReadNext(XbRdpSession *session,
                                     int poll_timeout_ms,
                                     XbRdpTlsMcsResult *result)
{
    static uint8_t packet[TLS_LIVE_RESPONSE_MAX];
    int packet_len = 0;
    int socket_error = 0;
    DWORD pdu_start = 0;
    XbRdpServerPduKind kind;
    XbRdpServerPduInfo local_info;

    if (session == NULL || session->tls == NULL) {
        return XBRDP_TLS_CONNECT_FAILED;
    }
    if (result != NULL) {
        result->last_pdu_process_ms = 0;
    }

    if (tls_buffered_app_len(session->tls) == 0 &&
        !wait_for_socket(session->fd, false, poll_timeout_ms, &socket_error)) {
        if (result != NULL) {
            result->socket_error = socket_error;
        }
        return XBRDP_TLS_READ_TIMEOUT;
    }

    if (!tls_read_rdp_packet(session->tls, packet, sizeof(packet), &packet_len, result)) {
        if (result != NULL) {
            result->server_response_len = packet_len;
            result->status = result->tls_error ? XBRDP_TLS_READ_FAILED : XBRDP_TLS_RESPONSE_TOO_LARGE;
        }
        return result != NULL ? result->status : XBRDP_TLS_READ_FAILED;
    }

    pdu_start = GetTickCount();
    if (packet[0] == 0x03) {
        kind = XbRdp_ClassifyServerPdu(packet, packet_len,
                                       result ? &result->server_response : &local_info);
    } else {
        XbRdpServerPduInfo *info = result ? &result->server_response : &local_info;
        kind = XbRdp_ApplyFastPathOutputPdu(packet,
                                            packet_len,
                                            session->framebuffer,
                                            session->framebuffer_width,
                                            session->framebuffer_height,
                                            info)
                   ? info->kind
                   : XBRDP_SERVER_PDU_UNKNOWN;
    }
    if (result != NULL) {
        result->server_response_len = packet_len;
        ++result->live_pdu_count;
        if (kind == XBRDP_SERVER_PDU_UPDATE) {
            ++result->update_pdu_count;
            if (packet[0] == 0x03) {
                XbRdp_ApplyBitmapUpdatePdu(packet,
                                           packet_len,
                                           session->framebuffer,
                                           session->framebuffer_width,
                                           session->framebuffer_height,
                                           &result->server_response);
            }
            if (result->server_response.pointer_update_type != 0) {
                ++result->pointer_update_count;
                result->pointer_response = result->server_response;
                if (result->server_response.pointer_has_image) {
                    if (result->active_pointer != NULL &&
                        XbRdp_TakeDecodedPointerImage(result->active_pointer)) {
                        store_pointer_cache_image(result, result->active_pointer);
                    }
                } else if (result->server_response.pointer_visible == 0) {
                    if (result->active_pointer != NULL) {
                        result->active_pointer->visible = 0;
                    }
                } else if (result->server_response.pointer_update_type == 0x000Au &&
                           activate_pointer_cache_image(result,
                                                        result->server_response.pointer_cache_index)) {
                    ++result->pointer_cache_hit_count;
                } else if (result->server_response.pointer_update_type == 0x000Au) {
                    ++result->pointer_cache_miss_count;
                } else if (result->server_response.pointer_update_type == 0x0006u) {
                    if (result->active_pointer != NULL) {
                        result->active_pointer->valid = 0;
                        result->active_pointer->visible = 1;
                    }
                }
            }
        }
        result->last_pdu_process_ms = (int)(GetTickCount() - pdu_start);
    }

    if (kind == XBRDP_SERVER_PDU_UNKNOWN) {
        if (result != NULL) {
            result->status = XBRDP_TLS_SERVER_RESPONSE_FAILED;
        }
        return XBRDP_TLS_SERVER_RESPONSE_FAILED;
    }

    if (result != NULL) {
        result->status = XBRDP_TLS_OK;
    }
    return XBRDP_TLS_OK;
}

XbRdpTlsStatus XbRdp_TlsMcsProbe(const char *host,
                                 int port,
                                 const char *domain,
                                 const char *username,
                                 const char *password,
                                 int connect_timeout_ms,
                                 int io_timeout_ms,
                                 XbRdpTlsMcsResult *result)
{
    XbRdpSession *session = NULL;
    XbRdpTlsStatus status = XbRdp_SessionOpen(host,
                                              port,
                                              domain,
                                              username,
                                              password,
                                              XBRDP_MCS_DEFAULT_WIDTH,
                                              XBRDP_MCS_DEFAULT_HEIGHT,
                                              XBRDP_MCS_DEFAULT_DEPTH,
                                              connect_timeout_ms,
                                              io_timeout_ms,
                                              &session,
                                              result);
    XbRdp_SessionClose(session);
    return status;
}

const char *XbRdpTlsStatus_Name(XbRdpTlsStatus status)
{
    switch (status) {
        case XBRDP_TLS_OK:
            return "ok";
        case XBRDP_TLS_CONNECT_FAILED:
            return "connect failed";
        case XBRDP_TLS_NEGOTIATION_FAILED:
            return "negotiation failed";
        case XBRDP_TLS_UNEXPECTED_PROTOCOL:
            return "unexpected protocol";
        case XBRDP_TLS_MCS_BUILD_FAILED:
            return "MCS build failed";
        case XBRDP_TLS_INIT_FAILED:
            return "TLS init failed";
        case XBRDP_TLS_WRITE_FAILED:
            return "TLS write failed";
        case XBRDP_TLS_READ_FAILED:
            return "TLS read failed";
        case XBRDP_TLS_READ_TIMEOUT:
            return "read timeout";
        case XBRDP_TLS_RESPONSE_TOO_LARGE:
            return "response too large";
        case XBRDP_TLS_MCS_PARSE_FAILED:
            return "MCS parse failed";
        case XBRDP_TLS_ATTACH_FAILED:
            return "MCS attach failed";
        case XBRDP_TLS_CHANNEL_JOIN_FAILED:
            return "MCS channel join failed";
        case XBRDP_TLS_CLIENT_INFO_FAILED:
            return "Client Info failed";
        case XBRDP_TLS_ACTIVATION_FAILED:
            return "activation failed";
        case XBRDP_TLS_SERVER_RESPONSE_FAILED:
            return "server response failed";
        default:
            return "unknown";
    }
}
