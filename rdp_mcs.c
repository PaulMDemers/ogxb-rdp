#include "rdp_mcs.h"

#include <stdbool.h>
#include <stddef.h>
#include <string.h>

#define X224_TPDU_DATA 0xF0u

#define BER_CLASS_UNIVERSAL 0
#define BER_CLASS_APPLICATION 1
#define BER_CONSTRUCTED 1
#define BER_TAG_BOOLEAN 1
#define BER_TAG_INTEGER 2
#define BER_TAG_OCTET_STRING 4
#define BER_TAG_ENUMERATED 10
#define BER_TAG_SEQUENCE 16
#define BER_TAG_CONNECT_INITIAL 101
#define BER_TAG_CONNECT_RESPONSE 102

#define GCC_CLIENT_CORE 0xC001u
#define GCC_CLIENT_SECURITY 0xC002u
#define GCC_CLIENT_NETWORK 0xC003u
#define GCC_CLIENT_CLUSTER 0xC004u

#define GCC_SERVER_CORE 0x0C01u
#define GCC_SERVER_SECURITY 0x0C02u
#define GCC_SERVER_NETWORK 0x0C03u

#define MCS_EDRQ 1u
#define MCS_AURQ 10u
#define MCS_AUCF 11u
#define MCS_CJRQ 14u
#define MCS_CJCF 15u

typedef struct ByteWriter {
    uint8_t *data;
    int capacity;
    int offset;
    bool ok;
} ByteWriter;

typedef struct ByteReader {
    const uint8_t *data;
    int length;
    int offset;
} ByteReader;

static void bw_init(ByteWriter *w, uint8_t *data, int capacity)
{
    w->data = data;
    w->capacity = capacity;
    w->offset = 0;
    w->ok = data != NULL && capacity > 0;
}

static bool bw_reserve(ByteWriter *w, int count)
{
    if (!w->ok || count < 0 || w->offset > w->capacity - count) {
        w->ok = false;
        return false;
    }
    return true;
}

static void bw_u8(ByteWriter *w, uint8_t value)
{
    if (bw_reserve(w, 1)) {
        w->data[w->offset++] = value;
    }
}

static void bw_bytes(ByteWriter *w, const void *src, int count)
{
    if (bw_reserve(w, count)) {
        memcpy(w->data + w->offset, src, (size_t)count);
        w->offset += count;
    }
}

static void bw_zero(ByteWriter *w, int count)
{
    if (bw_reserve(w, count)) {
        memset(w->data + w->offset, 0, (size_t)count);
        w->offset += count;
    }
}

static void bw_u16_be(ByteWriter *w, uint16_t value)
{
    bw_u8(w, (uint8_t)(value >> 8));
    bw_u8(w, (uint8_t)value);
}

static void bw_u16_le(ByteWriter *w, uint16_t value)
{
    bw_u8(w, (uint8_t)value);
    bw_u8(w, (uint8_t)(value >> 8));
}

static void bw_u32_le(ByteWriter *w, uint32_t value)
{
    bw_u8(w, (uint8_t)value);
    bw_u8(w, (uint8_t)(value >> 8));
    bw_u8(w, (uint8_t)(value >> 16));
    bw_u8(w, (uint8_t)(value >> 24));
}

static void write_u16_be_at(uint8_t *dst, int offset, uint16_t value)
{
    dst[offset] = (uint8_t)(value >> 8);
    dst[offset + 1] = (uint8_t)value;
}

static void write_u16_le_at(uint8_t *dst, int offset, uint16_t value)
{
    dst[offset] = (uint8_t)value;
    dst[offset + 1] = (uint8_t)(value >> 8);
}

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

static void bw_ber_length(ByteWriter *w, int length)
{
    if (length < 0x80) {
        bw_u8(w, (uint8_t)length);
    } else if (length <= 0xFF) {
        bw_u8(w, 0x81);
        bw_u8(w, (uint8_t)length);
    } else {
        bw_u8(w, 0x82);
        bw_u8(w, (uint8_t)(length >> 8));
        bw_u8(w, (uint8_t)length);
    }
}

static void bw_ber_high_tag(ByteWriter *w, int ber_class, bool constructed, int tag)
{
    bw_u8(w, (uint8_t)((ber_class << 6) | (constructed ? 0x20 : 0) | 0x1F));
    bw_u8(w, (uint8_t)tag);
}

static void bw_ber_integer(ByteWriter *w, uint32_t value)
{
    uint8_t bytes[5];
    int count = 0;

    if (value == 0) {
        bytes[count++] = 0;
    } else {
        bool started = false;
        for (int shift = 24; shift >= 0; shift -= 8) {
            uint8_t b = (uint8_t)(value >> shift);
            if (b != 0 || started) {
                bytes[count++] = b;
                started = true;
            }
        }
        if ((bytes[0] & 0x80u) != 0) {
            memmove(bytes + 1, bytes, (size_t)count);
            bytes[0] = 0;
            ++count;
        }
    }

    bw_u8(w, BER_TAG_INTEGER);
    bw_ber_length(w, count);
    bw_bytes(w, bytes, count);
}

static void bw_ber_boolean(ByteWriter *w, bool value)
{
    bw_u8(w, BER_TAG_BOOLEAN);
    bw_u8(w, 1);
    bw_u8(w, value ? 0xFF : 0);
}

static int bw_start_sequence(ByteWriter *w)
{
    int pos = w->offset;
    bw_u8(w, 0x30);
    bw_u8(w, 0x82);
    bw_u16_be(w, 0);
    return pos;
}

static void bw_finish_sequence(ByteWriter *w, int pos)
{
    write_u16_be_at(w->data, pos + 2, (uint16_t)(w->offset - pos - 4));
}

static void bw_domain_parameters(ByteWriter *w,
                                 uint32_t max_channels,
                                 uint32_t max_users,
                                 uint32_t max_tokens,
                                 uint32_t priorities,
                                 uint32_t throughput,
                                 uint32_t height,
                                 uint32_t max_pdu,
                                 uint32_t version)
{
    int seq = bw_start_sequence(w);
    bw_ber_integer(w, max_channels);
    bw_ber_integer(w, max_users);
    bw_ber_integer(w, max_tokens);
    bw_ber_integer(w, priorities);
    bw_ber_integer(w, throughput);
    bw_ber_integer(w, height);
    bw_ber_integer(w, max_pdu);
    bw_ber_integer(w, version);
    bw_finish_sequence(w, seq);
}

static int bw_start_octet_string(ByteWriter *w)
{
    int pos = w->offset;
    bw_u8(w, BER_TAG_OCTET_STRING);
    bw_u8(w, 0x82);
    bw_u16_be(w, 0);
    return pos;
}

static void bw_finish_octet_string(ByteWriter *w, int pos)
{
    write_u16_be_at(w->data, pos + 2, (uint16_t)(w->offset - pos - 4));
}

static void bw_per_length(ByteWriter *w, int length)
{
    if (length < 0x80) {
        bw_u8(w, (uint8_t)length);
    } else {
        bw_u8(w, (uint8_t)(0x80 | ((length >> 8) & 0x7F)));
        bw_u8(w, (uint8_t)length);
    }
}

static int bw_start_gcc_block(ByteWriter *w, uint16_t type)
{
    int pos = w->offset;
    bw_u16_le(w, type);
    bw_u16_le(w, 0);
    return pos;
}

static void bw_finish_gcc_block(ByteWriter *w, int pos)
{
    write_u16_le_at(w->data, pos + 2, (uint16_t)(w->offset - pos));
}

static void bw_fixed_utf16_ascii(ByteWriter *w, const char *text, int byte_count)
{
    int start = w->offset;
    int max_chars = byte_count / 2 - 1;

    if (text == NULL) {
        text = "";
    }

    while (*text != '\0' && max_chars-- > 0) {
        bw_u16_le(w, (uint8_t)*text++);
    }

    if (w->offset < start + byte_count) {
        bw_zero(w, start + byte_count - w->offset);
    }
}

static void bw_client_core(ByteWriter *w,
                           uint16_t width,
                           uint16_t height,
                           uint16_t depth,
                           uint32_t selected_protocol,
                           const char *client_name)
{
    uint16_t high_color = 0x0010;
    uint16_t post_beta_depth = 0xCA02;
    uint16_t early_flags = 0x0001 | 0x0008 | 0x0020;

    if (depth >= 24) {
        high_color = 0x0018;
        post_beta_depth = 0xCA03;
    } else if (depth == 15) {
        high_color = 0x000F;
    } else if (depth == 8) {
        high_color = 0x0008;
        post_beta_depth = 0xCA01;
    }

    int block = bw_start_gcc_block(w, GCC_CLIENT_CORE);
    bw_u32_le(w, 0x00080004);
    bw_u16_le(w, width);
    bw_u16_le(w, height);
    bw_u16_le(w, 0xCA01);
    bw_u16_le(w, 0xAA03);
    bw_u32_le(w, 0x00000409);
    bw_u32_le(w, 2600);
    bw_fixed_utf16_ascii(w, client_name, 32);
    bw_u32_le(w, 4);
    bw_u32_le(w, 0);
    bw_u32_le(w, 12);
    bw_fixed_utf16_ascii(w, "", 64);
    bw_u16_le(w, post_beta_depth);
    bw_u16_le(w, 1);
    bw_u32_le(w, 0);
    bw_u16_le(w, high_color);
    bw_u16_le(w, 0x000F);
    if (depth >= 32) {
        early_flags |= 0x0002;
    }
    bw_u16_le(w, early_flags);
    bw_fixed_utf16_ascii(w, "", 64);
    bw_u8(w, 6);
    bw_u8(w, 0);
    bw_u32_le(w, selected_protocol);
    bw_finish_gcc_block(w, block);
}

static void bw_client_data(ByteWriter *w,
                           uint16_t width,
                           uint16_t height,
                           uint16_t depth,
                           uint32_t selected_protocol,
                           const char *client_name)
{
    bw_client_core(w, width, height, depth, selected_protocol, client_name);

    int cluster = bw_start_gcc_block(w, GCC_CLIENT_CLUSTER);
    bw_u32_le(w, 0);
    bw_u32_le(w, 0);
    bw_finish_gcc_block(w, cluster);

    int security = bw_start_gcc_block(w, GCC_CLIENT_SECURITY);
    if (selected_protocol == 0) {
        bw_u32_le(w, 0x00000003);
    } else {
        bw_u32_le(w, 0);
    }
    bw_u32_le(w, 0);
    bw_finish_gcc_block(w, security);

    int network = bw_start_gcc_block(w, GCC_CLIENT_NETWORK);
    bw_u32_le(w, 0);
    bw_finish_gcc_block(w, network);
}

int XbRdp_BuildMcsConnectInitial(uint8_t *dst,
                                 int dst_size,
                                 uint16_t width,
                                 uint16_t height,
                                 uint16_t depth,
                                 uint32_t selected_protocol,
                                 const char *client_name)
{
    ByteWriter w;
    int tpkt_len_pos;
    int app_len_pos;
    int content_start;
    int user_data_pos;
    int gcc_len_pos;
    int gcc_user_len_pos;
    int client_data_start;
    int client_data_len;

    bw_init(&w, dst, dst_size);
    bw_u8(&w, 0x03);
    bw_u8(&w, 0x00);
    tpkt_len_pos = w.offset;
    bw_u16_be(&w, 0);
    bw_u8(&w, 0x02);
    bw_u8(&w, X224_TPDU_DATA);
    bw_u8(&w, 0x80);

    bw_ber_high_tag(&w, BER_CLASS_APPLICATION, true, BER_TAG_CONNECT_INITIAL);
    bw_u8(&w, 0x82);
    app_len_pos = w.offset;
    bw_u16_be(&w, 0);
    content_start = w.offset;

    bw_u8(&w, BER_TAG_OCTET_STRING);
    bw_u8(&w, 1);
    bw_u8(&w, 1);
    bw_u8(&w, BER_TAG_OCTET_STRING);
    bw_u8(&w, 1);
    bw_u8(&w, 1);
    bw_ber_boolean(&w, true);
    bw_domain_parameters(&w, 34, 2, 0, 1, 0, 1, 65535, 2);
    bw_domain_parameters(&w, 1, 1, 1, 1, 0, 1, 1056, 2);
    bw_domain_parameters(&w, 65535, 65535, 65535, 1, 0, 1, 65535, 2);

    user_data_pos = bw_start_octet_string(&w);
    bw_u8(&w, 0x00);
    bw_u8(&w, 0x05);
    bw_u8(&w, 0x00);
    bw_u8(&w, 0x14);
    bw_u8(&w, 0x7C);
    bw_u8(&w, 0x00);
    bw_u8(&w, 0x01);
    gcc_len_pos = w.offset;
    bw_u16_be(&w, 0);
    bw_u8(&w, 0x00);
    bw_u8(&w, 0x08);
    bw_u8(&w, 0x00);
    bw_u8(&w, 0x10);
    bw_u8(&w, 0x00);
    bw_u8(&w, 0x01);
    bw_u8(&w, 0xC0);
    bw_u8(&w, 0x00);
    bw_bytes(&w, "Duca", 4);
    gcc_user_len_pos = w.offset;
    bw_u16_be(&w, 0);
    client_data_start = w.offset;
    bw_client_data(&w, width, height, depth, selected_protocol, client_name);
    client_data_len = w.offset - client_data_start;
    write_u16_be_at(w.data, gcc_len_pos, (uint16_t)(0x8000u | (uint16_t)(client_data_len + 14)));
    write_u16_be_at(w.data, gcc_user_len_pos, (uint16_t)(0x8000u | (uint16_t)client_data_len));
    bw_finish_octet_string(&w, user_data_pos);

    write_u16_be_at(w.data, app_len_pos, (uint16_t)(w.offset - content_start));
    write_u16_be_at(w.data, tpkt_len_pos, (uint16_t)w.offset);

    return w.ok ? w.offset : -1;
}

void XbRdpMcsResult_Init(XbRdpMcsResult *result)
{
    if (result != NULL) {
        memset(result, 0, sizeof(*result));
        result->status = XBRDP_MCS_BAD_TPKT;
    }
}

void XbRdpMcsJoinResult_Init(XbRdpMcsJoinResult *result)
{
    if (result != NULL) {
        memset(result, 0, sizeof(*result));
        result->status = XBRDP_MCS_BAD_TPKT;
    }
}

static void bw_tpkt_x224_data(ByteWriter *w)
{
    bw_u8(w, 0x03);
    bw_u8(w, 0x00);
    bw_u16_be(w, 0);
    bw_u8(w, 0x02);
    bw_u8(w, X224_TPDU_DATA);
    bw_u8(w, 0x80);
}

static int bw_finish_tpkt_x224(ByteWriter *w)
{
    if (!w->ok || w->offset > 0xFFFF) {
        return -1;
    }
    write_u16_be_at(w->data, 2, (uint16_t)w->offset);
    return w->offset;
}

static bool validate_tpkt_x224_data(const uint8_t *packet, int packet_len)
{
    return packet != NULL &&
           packet_len >= 8 &&
           packet[0] == 0x03 &&
           packet[1] == 0x00 &&
           read_u16_be(packet + 2) == packet_len &&
           packet[4] == 0x02 &&
           packet[5] == X224_TPDU_DATA &&
           packet[6] == 0x80;
}

static bool br_read(ByteReader *r, uint8_t *value)
{
    if (r->offset >= r->length) {
        return false;
    }
    *value = r->data[r->offset++];
    return true;
}

static bool br_read_length(ByteReader *r, int *length)
{
    uint8_t first;
    if (!br_read(r, &first)) {
        return false;
    }
    if ((first & 0x80u) == 0) {
        *length = first;
        return true;
    }
    int octets = first & 0x7Fu;
    if (octets == 0 || octets > 2 || r->offset > r->length - octets) {
        return false;
    }
    int value = 0;
    while (octets-- > 0) {
        value = (value << 8) | r->data[r->offset++];
    }
    *length = value;
    return true;
}

static bool br_read_tag(ByteReader *r, int *ber_class, bool *constructed, int *tag)
{
    uint8_t first;
    if (!br_read(r, &first)) {
        return false;
    }
    *ber_class = first >> 6;
    *constructed = (first & 0x20u) != 0;
    *tag = first & 0x1Fu;
    if (*tag == 0x1F) {
        uint8_t next;
        if (!br_read(r, &next)) {
            return false;
        }
        *tag = next;
    }
    return true;
}

static bool br_read_simple_int(ByteReader *r, int expected_tag, int *value)
{
    int ber_class;
    int tag;
    int length;
    bool constructed;
    if (!br_read_tag(r, &ber_class, &constructed, &tag) ||
        ber_class != BER_CLASS_UNIVERSAL ||
        constructed ||
        tag != expected_tag ||
        !br_read_length(r, &length) ||
        length <= 0 ||
        length > 4 ||
        r->offset > r->length - length) {
        return false;
    }

    int v = 0;
    while (length-- > 0) {
        v = (v << 8) | r->data[r->offset++];
    }
    *value = v;
    return true;
}

static bool br_skip_domain_params(ByteReader *r)
{
    int ber_class;
    int tag;
    int length;
    bool constructed;
    if (!br_read_tag(r, &ber_class, &constructed, &tag) ||
        ber_class != BER_CLASS_UNIVERSAL ||
        !constructed ||
        tag != BER_TAG_SEQUENCE ||
        !br_read_length(r, &length) ||
        r->offset > r->length - length) {
        return false;
    }
    r->offset += length;
    return true;
}

static bool br_read_octet_slice(ByteReader *r, const uint8_t **data, int *length)
{
    int ber_class;
    int tag;
    bool constructed;
    if (!br_read_tag(r, &ber_class, &constructed, &tag) ||
        ber_class != BER_CLASS_UNIVERSAL ||
        constructed ||
        tag != BER_TAG_OCTET_STRING ||
        !br_read_length(r, length) ||
        r->offset > r->length - *length) {
        return false;
    }
    *data = r->data + r->offset;
    r->offset += *length;
    return true;
}

static int read_per_length(const uint8_t *data, int length, int *consumed)
{
    if (length <= 0) {
        *consumed = 0;
        return 0;
    }
    if ((data[0] & 0x80u) == 0) {
        *consumed = 1;
        return data[0];
    }
    if (length < 2) {
        *consumed = 1;
        return 0;
    }
    *consumed = 2;
    return ((data[0] & 0x7Fu) << 8) | data[1];
}

static bool parse_server_blocks(const uint8_t *data, int length, XbRdpMcsResult *result)
{
    int offset = 0;
    bool saw_network = false;

    while (offset + 4 <= length) {
        uint16_t type = read_u16_le(data + offset);
        uint16_t block_len = read_u16_le(data + offset + 2);
        const uint8_t *block;

        if (block_len < 4 || block_len > length - offset) {
            break;
        }
        block = data + offset + 4;

        if (type == GCC_SERVER_CORE && block_len >= 8) {
            result->server_core_version = read_u32_le(block);
            if (block_len >= 12) {
                result->server_requested_protocols = read_u32_le(block + 4);
            }
            if (block_len >= 16) {
                result->server_early_capability_flags = read_u32_le(block + 8);
            }
        } else if (type == GCC_SERVER_SECURITY && block_len >= 12) {
            result->encryption_method = read_u32_le(block);
            result->encryption_level = read_u32_le(block + 4);
        } else if (type == GCC_SERVER_NETWORK && block_len >= 8) {
            uint16_t count = read_u16_le(block + 2);
            result->io_channel_id = read_u16_le(block);
            result->channel_count = count > 8 ? 8 : count;
            for (uint16_t i = 0; i < result->channel_count && 4 + i * 2 + 2 <= block_len - 4; ++i) {
                result->channel_ids[i] = read_u16_le(block + 4 + i * 2);
            }
            saw_network = true;
        }

        offset += block_len;
    }

    return saw_network;
}

static bool parse_gcc_response(const uint8_t *gcc, int gcc_len, XbRdpMcsResult *result)
{
    static const uint8_t server_key[4] = { 'M', 'c', 'D', 'n' };

    for (int i = 0; i <= gcc_len - 5; ++i) {
        if (memcmp(gcc + i, server_key, sizeof(server_key)) == 0) {
            int consumed = 0;
            int offset = i + 4;
            int user_len = read_per_length(gcc + offset, gcc_len - offset, &consumed);
            offset += consumed;
            if (offset > gcc_len) {
                return false;
            }
            if (user_len > gcc_len - offset) {
                user_len = gcc_len - offset;
            }
            return parse_server_blocks(gcc + offset, user_len, result);
        }
    }

    return false;
}

XbRdpMcsStatus XbRdp_ParseMcsConnectResponse(const uint8_t *packet,
                                             int packet_len,
                                             XbRdpMcsResult *result)
{
    ByteReader r;
    int ber_class;
    int tag;
    int length;
    bool constructed;
    const uint8_t *gcc;
    int gcc_len;

    XbRdpMcsResult_Init(result);
    if (packet == NULL || packet_len < 12 || packet[0] != 0x03 || packet[1] != 0x00 ||
        read_u16_be(packet + 2) != packet_len) {
        if (result != NULL) {
            result->status = XBRDP_MCS_BAD_TPKT;
        }
        return XBRDP_MCS_BAD_TPKT;
    }

    if (packet[4] != 0x02 || packet[5] != X224_TPDU_DATA || packet[6] != 0x80) {
        if (result != NULL) {
            result->status = XBRDP_MCS_BAD_X224;
        }
        return XBRDP_MCS_BAD_X224;
    }

    r.data = packet + 7;
    r.length = packet_len - 7;
    r.offset = 0;
    if (!br_read_tag(&r, &ber_class, &constructed, &tag) ||
        ber_class != BER_CLASS_APPLICATION ||
        !constructed ||
        tag != BER_TAG_CONNECT_RESPONSE ||
        !br_read_length(&r, &length) ||
        r.offset > r.length - length) {
        if (result != NULL) {
            result->status = XBRDP_MCS_BAD_BER;
        }
        return XBRDP_MCS_BAD_BER;
    }

    int end = r.offset + length;
    int mcs_result = 0;
    int called_id = 0;
    if (!br_read_simple_int(&r, BER_TAG_ENUMERATED, &mcs_result) ||
        !br_read_simple_int(&r, BER_TAG_INTEGER, &called_id) ||
        !br_skip_domain_params(&r) ||
        !br_read_octet_slice(&r, &gcc, &gcc_len) ||
        r.offset > end) {
        if (result != NULL) {
            result->status = XBRDP_MCS_BAD_BER;
        }
        return XBRDP_MCS_BAD_BER;
    }

    if (result != NULL) {
        result->mcs_result = mcs_result;
        result->called_connect_id = called_id;
    }
    if (mcs_result != 0) {
        if (result != NULL) {
            result->status = XBRDP_MCS_NONZERO_RESULT;
        }
        return XBRDP_MCS_NONZERO_RESULT;
    }

    if (!parse_gcc_response(gcc, gcc_len, result)) {
        if (result != NULL) {
            result->status = XBRDP_MCS_MISSING_SERVER_NETWORK;
        }
        return XBRDP_MCS_MISSING_SERVER_NETWORK;
    }

    if (result != NULL) {
        result->status = XBRDP_MCS_OK;
    }
    return XBRDP_MCS_OK;
}

int XbRdp_BuildMcsErectDomainRequest(uint8_t *dst, int dst_size)
{
    ByteWriter w;

    bw_init(&w, dst, dst_size);
    bw_tpkt_x224_data(&w);
    bw_u8(&w, (uint8_t)(MCS_EDRQ << 2));
    bw_u16_be(&w, 1);
    bw_u16_be(&w, 1);
    return bw_finish_tpkt_x224(&w);
}

int XbRdp_BuildMcsAttachUserRequest(uint8_t *dst, int dst_size)
{
    ByteWriter w;

    bw_init(&w, dst, dst_size);
    bw_tpkt_x224_data(&w);
    bw_u8(&w, (uint8_t)(MCS_AURQ << 2));
    return bw_finish_tpkt_x224(&w);
}

XbRdpMcsStatus XbRdp_ParseMcsAttachUserConfirm(const uint8_t *packet,
                                               int packet_len,
                                               XbRdpMcsJoinResult *result)
{
    uint8_t opcode;
    uint8_t mcs_result;

    XbRdpMcsJoinResult_Init(result);
    if (!validate_tpkt_x224_data(packet, packet_len)) {
        if (result != NULL) {
            result->status = XBRDP_MCS_BAD_TPKT;
        }
        return XBRDP_MCS_BAD_TPKT;
    }

    if (packet_len < 11) {
        if (result != NULL) {
            result->status = XBRDP_MCS_BAD_BER;
        }
        return XBRDP_MCS_BAD_BER;
    }

    opcode = packet[7];
    if ((opcode >> 2) != MCS_AUCF || (opcode & 2u) == 0) {
        if (result != NULL) {
            result->status = XBRDP_MCS_BAD_BER;
        }
        return XBRDP_MCS_BAD_BER;
    }

    mcs_result = packet[8];
    if (result != NULL) {
        result->mcs_result = mcs_result;
    }
    if (mcs_result != 0) {
        if (result != NULL) {
            result->status = XBRDP_MCS_NONZERO_RESULT;
        }
        return XBRDP_MCS_NONZERO_RESULT;
    }

    if (result != NULL) {
        result->user_channel_id = read_u16_be(packet + 9);
        result->joined_channel_id = result->user_channel_id;
        result->status = XBRDP_MCS_OK;
    }
    return XBRDP_MCS_OK;
}

int XbRdp_BuildMcsChannelJoinRequest(uint8_t *dst,
                                     int dst_size,
                                     uint16_t initiator,
                                     uint16_t channel_id)
{
    ByteWriter w;

    bw_init(&w, dst, dst_size);
    bw_tpkt_x224_data(&w);
    bw_u8(&w, (uint8_t)(MCS_CJRQ << 2));
    bw_u16_be(&w, initiator);
    bw_u16_be(&w, channel_id);
    return bw_finish_tpkt_x224(&w);
}

XbRdpMcsStatus XbRdp_ParseMcsChannelJoinConfirm(const uint8_t *packet,
                                                int packet_len,
                                                uint16_t expected_channel_id,
                                                XbRdpMcsJoinResult *result)
{
    uint8_t opcode;
    uint8_t mcs_result;
    uint16_t joined_channel;

    XbRdpMcsJoinResult_Init(result);
    if (!validate_tpkt_x224_data(packet, packet_len)) {
        if (result != NULL) {
            result->status = XBRDP_MCS_BAD_TPKT;
        }
        return XBRDP_MCS_BAD_TPKT;
    }

    if (packet_len < 15) {
        if (result != NULL) {
            result->status = XBRDP_MCS_BAD_BER;
        }
        return XBRDP_MCS_BAD_BER;
    }

    opcode = packet[7];
    if ((opcode >> 2) != MCS_CJCF || (opcode & 2u) == 0) {
        if (result != NULL) {
            result->status = XBRDP_MCS_BAD_BER;
        }
        return XBRDP_MCS_BAD_BER;
    }

    mcs_result = packet[8];
    joined_channel = read_u16_be(packet + 13);
    if (result != NULL) {
        result->mcs_result = mcs_result;
        result->user_channel_id = read_u16_be(packet + 9);
        result->requested_channel_id = read_u16_be(packet + 11);
        result->joined_channel_id = joined_channel;
    }

    if (mcs_result != 0 || joined_channel != expected_channel_id) {
        if (result != NULL) {
            result->status = XBRDP_MCS_NONZERO_RESULT;
        }
        return XBRDP_MCS_NONZERO_RESULT;
    }

    if (result != NULL) {
        result->status = XBRDP_MCS_OK;
    }
    return XBRDP_MCS_OK;
}

const char *XbRdpMcsStatus_Name(XbRdpMcsStatus status)
{
    switch (status) {
        case XBRDP_MCS_OK:
            return "ok";
        case XBRDP_MCS_BUFFER_TOO_SMALL:
            return "buffer too small";
        case XBRDP_MCS_BAD_TPKT:
            return "bad TPKT";
        case XBRDP_MCS_BAD_X224:
            return "bad X.224";
        case XBRDP_MCS_BAD_BER:
            return "bad BER";
        case XBRDP_MCS_NONZERO_RESULT:
            return "nonzero MCS result";
        case XBRDP_MCS_MISSING_GCC:
            return "missing GCC response";
        case XBRDP_MCS_MISSING_SERVER_NETWORK:
            return "missing server network data";
        default:
            return "unknown";
    }
}
