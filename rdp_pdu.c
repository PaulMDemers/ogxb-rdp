#include "rdp_pdu.h"

#include "rdp_config.h"

#include <stdbool.h>
#include <stddef.h>
#include <string.h>
#include <windows.h>

#define X224_TPDU_DATA 0xF0u

#define MCS_SDRQ 25u
#define MCS_SDIN 26u
#define MCS_DPUM 8u

#define SEC_INFO_PKT 0x0040u
#define SEC_LICENSE_PKT 0x0080u

#define LICENSE_ERROR_ALERT 0xFFu
#define LICENSE_STATUS_VALID_CLIENT 0x00000007u
#define LICENSE_STATE_NO_TRANSITION 0x00000002u

#define INFO_MOUSE 0x00000001u
#define INFO_DISABLECTRLALTDEL 0x00000002u
#define INFO_AUTOLOGON 0x00000008u
#define INFO_UNICODE 0x00000010u
#define INFO_LOGONNOTIFY 0x00000040u
#define INFO_ENABLEWINDOWSKEY 0x00000100u
#define INFO_LOGONERRORS 0x00010000u
#define INFO_NOAUDIOPLAYBACK 0x00080000u

#define PERF_DISABLE_WALLPAPER 0x00000001u
#define PERF_DISABLE_FULLWINDOWDRAG 0x00000002u
#define PERF_DISABLE_MENUANIMATIONS 0x00000004u
#define PERF_DISABLE_THEMING 0x00000008u
#define PERF_DISABLE_CURSOR_SHADOW 0x00000020u
#define PERF_DISABLE_CURSORSETTINGS 0x00000040u

#define PDUTYPE_DEMANDACTIVEPDU 0x01u
#define PDUTYPE_CONFIRMACTIVEPDU 0x03u
#define PDUTYPE_DEACTIVATEALLPDU 0x06u
#define PDUTYPE_DATAPDU 0x07u

#define PDUTYPE2_CONTROL 0x14u
#define PDUTYPE2_UPDATE 0x02u
#define PDUTYPE2_INPUT 0x1Cu
#define PDUTYPE2_SYNCHRONIZE 0x1Fu
#define PDUTYPE2_FONTLIST 0x27u
#define PDUTYPE2_FONTMAP 0x28u
#define PDUTYPE2_SAVE_SESSION_INFO 0x26u
#define PDUTYPE2_CLIENT_WINDOW_STATUS 0x23u
#define PDUTYPE2_REFRESH_RECT 0x21u
#define PDUTYPE2_BITMAPCACHE_PERSISTENT_LIST 0x2Bu

#define FASTPATH_OUTPUT_ACTION_FASTPATH 0x00u
#define FASTPATH_OUTPUT_ENCRYPTED 0x02u
#define FASTPATH_OUTPUT_COMPRESSION_USED 0x02u
#define FASTPATH_FRAGMENT_SINGLE 0x00u
#define FASTPATH_FRAGMENT_LAST 0x01u
#define FASTPATH_FRAGMENT_FIRST 0x02u
#define FASTPATH_FRAGMENT_NEXT 0x03u
#define FASTPATH_UPDATETYPE_BITMAP 0x01u
#define FASTPATH_UPDATETYPE_PTR_NULL 0x05u
#define FASTPATH_UPDATETYPE_PTR_DEFAULT 0x06u
#define FASTPATH_UPDATETYPE_PTR_POSITION 0x08u
#define FASTPATH_UPDATETYPE_COLOR 0x09u
#define FASTPATH_UPDATETYPE_CACHED 0x0Au
#define FASTPATH_UPDATETYPE_POINTER 0x0Bu

#define LOGON_EX_AUTORECONNECTCOOKIE 0x00000001u
#define LOGON_EX_LOGONERRORS 0x00000002u

#define UPDATETYPE_BITMAP 0x0001u
#define UPDATETYPE_POINTER 0x000Bu
#define BITMAP_COMPRESSION 0x0001u

#define PTRMSGTYPE_SYSTEM 0x0001u
#define PTRMSGTYPE_POSITION 0x0003u
#define PTRMSGTYPE_COLOR 0x0006u
#define PTRMSGTYPE_CACHED 0x0007u
#define PTRMSGTYPE_POINTER 0x0008u

#define SYSPTR_NULL 0x00000000u

#define RDP_CTL_REQUEST_CONTROL 1u
#define RDP_CTL_COOPERATE 4u

#define RDP_CAPSET_GENERAL 1u
#define RDP_CAPSET_BITMAP 2u
#define RDP_CAPSET_ORDER 3u
#define RDP_CAPSET_CONTROL 5u
#define RDP_CAPSET_ACTIVATE 7u
#define RDP_CAPSET_POINTER 8u
#define RDP_CAPSET_SHARE 9u
#define RDP_CAPSET_COLCACHE 10u
#define RDP_CAPSET_SOUND 12u
#define RDP_CAPSET_INPUT 13u
#define RDP_CAPSET_FONT 14u
#define RDP_CAPSET_BRUSHCACHE 15u
#define RDP_CAPSET_GLYPHCACHE 16u
#define RDP_CAPSET_BMPCACHE2 19u
#define RDP_CAPSET_VC 20u
#define RDP_CAPSET_MULTIFRAGMENTUPDATE 26u
#define RDP_CAPSET_LARGE_POINTER 27u

#define RDP_SOURCE "MSTSC"
#define RDP_SOURCE_LEN 6u
#define RDP_SHARE_USER_ID 0x03EAu
#define SHARE_SOURCE_BASE 1001u

#define FASTPATH_OUTPUT_SUPPORTED 0x0001u
#define NO_BITMAP_COMPRESSION_HDR 0x0400u
#define AUTORECONNECT_SUPPORTED 0x0008u
#define LONG_CREDENTIALS_SUPPORTED 0x0004u
#define INPUT_FLAG_SCANCODES 0x0001u
#define RDP_INPUT_SCANCODE 0x0004u
#define RDP_INPUT_MOUSE 0x8001u
#define FONTSUPPORT_FONTLIST 0x0001u
#define SOUND_BEEPS_FLAG 0x0001u
#define GLYPH_SUPPORT_FULL 0x0002u
#define LARGE_POINTER_FLAG_96X96 0x0001u

typedef struct ByteWriter {
    uint8_t *data;
    int capacity;
    int offset;
    bool ok;
} ByteWriter;

enum {
    RLE16_MAX_PIXELS = 1280 * 720,
    FASTPATH_FRAGMENT_MAX = 512 * 1024
};

static uint16_t rle16_pixels[RLE16_MAX_PIXELS];
static uint32_t rgb565_to_argb_lut[65536];
static bool rgb565_to_argb_lut_ready;
static uint8_t fastpath_fragment[FASTPATH_FRAGMENT_MAX];
static int fastpath_fragment_len;
static uint8_t fastpath_fragment_code;
static XbRdpPointerImage decoded_pointer_image;
static uint8_t decoded_pointer_image_ready;

static XbRdpServerPduKind classify_share_control(const uint8_t *data,
                                                 int length,
                                                 int offset,
                                                 uint16_t security_flags,
                                                 XbRdpServerPduInfo *info);
static void parse_save_session_info(const uint8_t *data,
                                    int length,
                                    int offset,
                                    XbRdpServerPduInfo *info);
static bool parse_bitmap_rectangles_data(const uint8_t *data,
                                         int length,
                                         int offset,
                                         uint16_t rect_count,
                                         uint32_t *framebuffer,
                                         int framebuffer_width,
                                         int framebuffer_height,
                                         XbRdpServerPduInfo *info);
static bool parse_pointer_update_data(const uint8_t *data,
                                      int length,
                                      uint8_t fastpath_update_code,
                                      XbRdpServerPduInfo *info);
static bool rle16_decompress(const uint8_t *src,
                             int src_len,
                             int width,
                             int height,
                             uint16_t *dst,
                             int dst_pixels);
static void blit_rgb565_words_to_framebuffer(const uint16_t *src,
                                             int src_width,
                                             int src_height,
                                             bool bottom_up,
                                             int dst_left,
                                             int dst_top,
                                             int draw_width,
                                             int draw_height,
                                             uint32_t *framebuffer,
                                             int framebuffer_width,
                                             int framebuffer_height);
static void blit_rgb565_bytes_to_framebuffer(const uint8_t *src,
                                             int src_width,
                                             int src_height,
                                             bool bottom_up,
                                             int dst_left,
                                             int dst_top,
                                             int draw_width,
                                             int draw_height,
                                             uint32_t *framebuffer,
                                             int framebuffer_width,
                                             int framebuffer_height);
static void blit_rgb565_words_row(uint32_t *dst, const uint16_t *src, int count);
static void blit_rgb565_bytes_row(uint32_t *dst, const uint8_t *src, int count);
static void record_bitmap_dirty_rect(XbRdpServerPduInfo *info,
                                     int dst_left,
                                     int dst_top,
                                     int draw_width,
                                     int draw_height,
                                     int framebuffer_width,
                                     int framebuffer_height);
static void record_bitmap_decode_ms(XbRdpServerPduInfo *info,
                                    unsigned long elapsed_ms);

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

static uint32_t rgb565_to_argb_expand(uint16_t pixel)
{
    uint32_t r = ((uint32_t)(pixel & 0xF800u) << 8) |
                 ((uint32_t)(pixel & 0xE000u) << 3);
    uint32_t g = ((uint32_t)(pixel & 0x07E0u) << 5) |
                 ((uint32_t)(pixel & 0x0600u) >> 1);
    uint32_t b = ((uint32_t)(pixel & 0x001Fu) << 3) |
                 ((uint32_t)(pixel & 0x001Cu) >> 2);
    return 0xFF000000u | r | g | b;
}

static void rgb565_to_argb_lut_init(void)
{
    if (rgb565_to_argb_lut_ready) {
        return;
    }

    for (uint32_t i = 0; i < 65536u; ++i) {
        rgb565_to_argb_lut[i] = rgb565_to_argb_expand((uint16_t)i);
    }
    rgb565_to_argb_lut_ready = true;
}

static void blit_rgb565_words_row(uint32_t *dst, const uint16_t *src, int count)
{
    int x = 0;

    for (; x + 7 < count; x += 8) {
        dst[x + 0] = rgb565_to_argb_lut[src[x + 0]];
        dst[x + 1] = rgb565_to_argb_lut[src[x + 1]];
        dst[x + 2] = rgb565_to_argb_lut[src[x + 2]];
        dst[x + 3] = rgb565_to_argb_lut[src[x + 3]];
        dst[x + 4] = rgb565_to_argb_lut[src[x + 4]];
        dst[x + 5] = rgb565_to_argb_lut[src[x + 5]];
        dst[x + 6] = rgb565_to_argb_lut[src[x + 6]];
        dst[x + 7] = rgb565_to_argb_lut[src[x + 7]];
    }
    for (; x < count; ++x) {
        dst[x] = rgb565_to_argb_lut[src[x]];
    }
}

static void blit_rgb565_bytes_row(uint32_t *dst, const uint8_t *src, int count)
{
    int x = 0;

    for (; x + 7 < count; x += 8) {
        dst[x + 0] = rgb565_to_argb_lut[read_u16_le(src + (x + 0) * 2)];
        dst[x + 1] = rgb565_to_argb_lut[read_u16_le(src + (x + 1) * 2)];
        dst[x + 2] = rgb565_to_argb_lut[read_u16_le(src + (x + 2) * 2)];
        dst[x + 3] = rgb565_to_argb_lut[read_u16_le(src + (x + 3) * 2)];
        dst[x + 4] = rgb565_to_argb_lut[read_u16_le(src + (x + 4) * 2)];
        dst[x + 5] = rgb565_to_argb_lut[read_u16_le(src + (x + 5) * 2)];
        dst[x + 6] = rgb565_to_argb_lut[read_u16_le(src + (x + 6) * 2)];
        dst[x + 7] = rgb565_to_argb_lut[read_u16_le(src + (x + 7) * 2)];
    }
    for (; x < count; ++x) {
        dst[x] = rgb565_to_argb_lut[read_u16_le(src + x * 2)];
    }
}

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

static void bw_zero(ByteWriter *w, int count)
{
    while (count-- > 0) {
        bw_u8(w, 0);
    }
}

static void bw_bytes(ByteWriter *w, const uint8_t *data, int count)
{
    if (bw_reserve(w, count)) {
        memcpy(w->data + w->offset, data, (size_t)count);
        w->offset += count;
    }
}

static void bw_per_length_be(ByteWriter *w, int length)
{
    if (length < 0 || length > 0x7FFF) {
        w->ok = false;
        return;
    }
    bw_u16_be(w, (uint16_t)(0x8000u | (uint16_t)length));
}

static void bw_tpkt_x224_mcs_send(ByteWriter *w,
                                  uint16_t initiator,
                                  uint16_t channel_id,
                                  int *tpkt_len_pos,
                                  int *mcs_len_pos,
                                  int *user_data_start)
{
    bw_u8(w, 0x03);
    bw_u8(w, 0x00);
    *tpkt_len_pos = w->offset;
    bw_u16_be(w, 0);
    bw_u8(w, 0x02);
    bw_u8(w, X224_TPDU_DATA);
    bw_u8(w, 0x80);

    bw_u8(w, (uint8_t)(MCS_SDRQ << 2));
    bw_u16_be(w, initiator);
    bw_u16_be(w, channel_id);
    bw_u8(w, 0x70);
    *mcs_len_pos = w->offset;
    bw_u16_be(w, 0);
    *user_data_start = w->offset;
}

static int bw_finish_tpkt_x224_mcs_send(ByteWriter *w,
                                        int tpkt_len_pos,
                                        int mcs_len_pos,
                                        int user_data_start)
{
    int user_data_len = w->offset - user_data_start;

    if (!w->ok || w->offset > 0xFFFF || user_data_len < 0 || user_data_len > 0x7FFF) {
        return -1;
    }

    write_u16_be_at(w->data, mcs_len_pos, (uint16_t)(0x8000u | (uint16_t)user_data_len));
    write_u16_be_at(w->data, tpkt_len_pos, (uint16_t)w->offset);
    return w->offset;
}

static int string_utf16_len(const char *text)
{
    return text == NULL ? 0 : (int)strlen(text) * 2;
}

static void bw_ascii_as_utf16le_null(ByteWriter *w, const char *text)
{
    const unsigned char *p = (const unsigned char *)(text == NULL ? "" : text);

    while (*p != '\0') {
        bw_u8(w, *p++);
        bw_u8(w, 0);
    }
    bw_u16_le(w, 0);
}

static void bw_zero_bytes(ByteWriter *w, int count)
{
    int i;

    for (i = 0; i < count; ++i) {
        bw_u8(w, 0);
    }
}

void XbRdpServerPduInfo_Init(XbRdpServerPduInfo *info)
{
    if (info == NULL) {
        return;
    }

    memset(info, 0, sizeof(*info));
    info->kind = XBRDP_SERVER_PDU_UNKNOWN;
}

int XbRdp_TakeDecodedPointerImage(XbRdpPointerImage *image)
{
    if (image == NULL || decoded_pointer_image_ready == 0) {
        return 0;
    }
    *image = decoded_pointer_image;
    decoded_pointer_image_ready = 0;
    return 1;
}

int XbRdp_BuildClientInfoPdu(uint8_t *dst,
                             int dst_size,
                             uint16_t initiator,
                             uint16_t channel_id,
                             const char *domain,
                             const char *username,
                             const char *password)
{
    ByteWriter w;
    int tpkt_len_pos;
    int mcs_len_pos;
    int user_data_start;
    int user_data_len;
    uint32_t flags = INFO_MOUSE |
                     INFO_DISABLECTRLALTDEL |
                     INFO_UNICODE |
                     INFO_LOGONNOTIFY |
                     INFO_ENABLEWINDOWSKEY |
                     INFO_LOGONERRORS |
                     INFO_NOAUDIOPLAYBACK;

    if (username != NULL && username[0] != '\0') {
        flags |= INFO_AUTOLOGON;
    }

    bw_init(&w, dst, dst_size);

    bw_u8(&w, 0x03);
    bw_u8(&w, 0x00);
    tpkt_len_pos = w.offset;
    bw_u16_be(&w, 0);
    bw_u8(&w, 0x02);
    bw_u8(&w, X224_TPDU_DATA);
    bw_u8(&w, 0x80);

    bw_u8(&w, (uint8_t)(MCS_SDRQ << 2));
    bw_u16_be(&w, initiator);
    bw_u16_be(&w, channel_id);
    bw_u8(&w, 0x70);
    mcs_len_pos = w.offset;
    bw_u16_be(&w, 0);

    user_data_start = w.offset;
    bw_u16_le(&w, SEC_INFO_PKT);
    bw_u16_le(&w, 0);

    bw_u32_le(&w, 0x00000409u);
    bw_u32_le(&w, flags);
    bw_u16_le(&w, (uint16_t)string_utf16_len(domain));
    bw_u16_le(&w, (uint16_t)string_utf16_len(username));
    bw_u16_le(&w, (uint16_t)string_utf16_len(password));
    bw_u16_le(&w, 0);
    bw_u16_le(&w, 0);

    bw_ascii_as_utf16le_null(&w, domain);
    bw_ascii_as_utf16le_null(&w, username);
    bw_ascii_as_utf16le_null(&w, password);
    bw_ascii_as_utf16le_null(&w, "");
    bw_ascii_as_utf16le_null(&w, "");

    bw_u16_le(&w, 0x0002u);
    bw_u16_le(&w, 2);
    bw_ascii_as_utf16le_null(&w, "");
    bw_u16_le(&w, 2);
    bw_ascii_as_utf16le_null(&w, "");
    bw_zero_bytes(&w, 172);
    bw_u32_le(&w, 0);
    bw_u32_le(&w, XBRDP_PERFORMANCE_FLAGS);

    if (!w.ok || w.offset > 0xFFFF) {
        return -1;
    }

    user_data_len = w.offset - user_data_start;
    if (user_data_len > 0x7FFF) {
        return -1;
    }

    write_u16_be_at(w.data, mcs_len_pos, (uint16_t)(0x8000u | (uint16_t)user_data_len));
    write_u16_be_at(w.data, tpkt_len_pos, (uint16_t)w.offset);
    return w.offset;
}

static uint16_t share_source_id(uint16_t initiator)
{
    return (uint16_t)(initiator + SHARE_SOURCE_BASE);
}

static void bw_cap_header(ByteWriter *w, uint16_t type, uint16_t length)
{
    bw_u16_le(w, type);
    bw_u16_le(w, length);
}

static void bw_cap_general(ByteWriter *w)
{
    bw_cap_header(w, RDP_CAPSET_GENERAL, 24);
    bw_u16_le(w, 1);
    bw_u16_le(w, 3);
    bw_u16_le(w, 0x0200);
    bw_u16_le(w, 0);
    bw_u16_le(w, 0);
    bw_u16_le(w, FASTPATH_OUTPUT_SUPPORTED |
                 NO_BITMAP_COMPRESSION_HDR |
                 AUTORECONNECT_SUPPORTED |
                 LONG_CREDENTIALS_SUPPORTED);
    bw_u16_le(w, 0);
    bw_u16_le(w, 0);
    bw_u16_le(w, 0);
    bw_u8(w, 0);
    bw_u8(w, 0);
}

static void bw_cap_bitmap(ByteWriter *w, uint16_t width, uint16_t height, uint16_t depth)
{
    bw_cap_header(w, RDP_CAPSET_BITMAP, 28);
    bw_u16_le(w, depth);
    bw_u16_le(w, 1);
    bw_u16_le(w, 1);
    bw_u16_le(w, 1);
    bw_u16_le(w, width);
    bw_u16_le(w, height);
    bw_u16_le(w, 0);
    bw_u16_le(w, 1);
    bw_u16_le(w, 1);
    bw_u8(w, 0);
    bw_u8(w, 0);
    bw_u16_le(w, 1);
    bw_u16_le(w, 0);
}

static void bw_cap_order(ByteWriter *w)
{
    uint8_t order_caps[32];

    memset(order_caps, 0, sizeof(order_caps));
    order_caps[0] = 1;
    order_caps[1] = 1;
    order_caps[2] = 1;
    order_caps[8] = 1;
    order_caps[9] = 1;
    order_caps[22] = 1;
    order_caps[27] = 1;

    bw_cap_header(w, RDP_CAPSET_ORDER, 88);
    bw_zero(w, 16);
    bw_zero(w, 4);
    bw_u16_le(w, 1);
    bw_u16_le(w, 20);
    bw_u16_le(w, 0);
    bw_u16_le(w, 1);
    bw_u16_le(w, 0);
    bw_u16_le(w, 0x002Au);
    bw_bytes(w, order_caps, sizeof(order_caps));
    bw_u16_le(w, 0);
    bw_u16_le(w, 0);
    bw_u32_le(w, 0);
    bw_u32_le(w, 0);
    bw_u16_le(w, 0);
    bw_u16_le(w, 0);
    bw_u16_le(w, 1252);
    bw_u16_le(w, 0);
}

static void bw_cap_bitmap_cache2(ByteWriter *w)
{
    bw_cap_header(w, RDP_CAPSET_BMPCACHE2, 40);
    bw_u16_le(w, 0);
    bw_u16_be(w, 3);
    bw_u32_le(w, 0x78);
    bw_u32_le(w, 0x78);
    bw_u32_le(w, 0x150);
    bw_zero(w, 20);
}

static void bw_cap_new_pointer(ByteWriter *w)
{
    bw_cap_header(w, RDP_CAPSET_POINTER, 10);
    bw_u16_le(w, 1);
    bw_u16_le(w, 20);
    bw_u16_le(w, 20);
}

static void bw_cap_control(ByteWriter *w)
{
    bw_cap_header(w, RDP_CAPSET_CONTROL, 12);
    bw_u16_be(w, 0);
    bw_u16_be(w, 0);
    bw_u16_le(w, 2);
    bw_u16_le(w, 2);
}

static void bw_cap_activate(ByteWriter *w)
{
    bw_cap_header(w, RDP_CAPSET_ACTIVATE, 12);
    bw_u16_be(w, 0);
    bw_u16_be(w, 0);
    bw_u16_be(w, 0);
    bw_u16_be(w, 0);
}

static void bw_cap_share(ByteWriter *w)
{
    bw_cap_header(w, RDP_CAPSET_SHARE, 8);
    bw_u16_be(w, 0);
    bw_u16_be(w, 0);
}

static void bw_cap_color_cache(ByteWriter *w)
{
    bw_cap_header(w, RDP_CAPSET_COLCACHE, 8);
    bw_u16_le(w, 6);
    bw_u16_be(w, 0);
}

static void bw_cap_brush_cache(ByteWriter *w)
{
    bw_cap_header(w, RDP_CAPSET_BRUSHCACHE, 8);
    bw_u32_le(w, 1);
}

static void bw_cap_virtual_channel(ByteWriter *w)
{
    bw_cap_header(w, RDP_CAPSET_VC, 8);
    bw_u32_le(w, 1);
}

static void bw_cap_input(ByteWriter *w)
{
    bw_cap_header(w, RDP_CAPSET_INPUT, 88);
    bw_u16_le(w, INPUT_FLAG_SCANCODES);
    bw_u16_le(w, 0);
    bw_u32_le(w, 0x00000409u);
    bw_u32_le(w, 4);
    bw_u32_le(w, 0);
    bw_u32_le(w, 12);
    bw_zero(w, 64);
}

static void bw_cap_sound(ByteWriter *w)
{
    bw_cap_header(w, RDP_CAPSET_SOUND, 8);
    bw_u16_le(w, SOUND_BEEPS_FLAG);
    bw_u16_le(w, 0);
}

static void bw_cap_font(ByteWriter *w)
{
    bw_cap_header(w, RDP_CAPSET_FONT, 8);
    bw_u16_le(w, FONTSUPPORT_FONTLIST);
    bw_u16_le(w, 0);
}

static void bw_cap_glyph_cache(ByteWriter *w)
{
    static const uint16_t entries[10] = { 254, 254, 254, 254, 254, 254, 254, 254, 254, 64 };
    static const uint16_t sizes[10] = { 4, 4, 8, 8, 16, 32, 64, 128, 256, 2048 };

    bw_cap_header(w, RDP_CAPSET_GLYPHCACHE, 52);
    for (int i = 0; i < 10; ++i) {
        bw_u16_le(w, entries[i]);
        bw_u16_le(w, sizes[i]);
    }
    bw_u32_le(w, 0x01000100u);
    bw_u16_le(w, GLYPH_SUPPORT_FULL);
    bw_u16_le(w, 0);
}

static void bw_cap_multifragment(ByteWriter *w)
{
    bw_cap_header(w, RDP_CAPSET_MULTIFRAGMENTUPDATE, 8);
    bw_u32_le(w, 0x0000FFFFu);
}

static void bw_cap_large_pointer(ByteWriter *w)
{
    bw_cap_header(w, RDP_CAPSET_LARGE_POINTER, 6);
    bw_u16_le(w, LARGE_POINTER_FLAG_96X96);
}

static void bw_confirm_caps(ByteWriter *w, uint16_t width, uint16_t height, uint16_t depth)
{
    bw_cap_general(w);
    bw_cap_bitmap(w, width, height, depth);
    bw_cap_order(w);
    bw_cap_bitmap_cache2(w);
    bw_cap_new_pointer(w);
    bw_cap_color_cache(w);
    bw_cap_activate(w);
    bw_cap_control(w);
    bw_cap_share(w);
    bw_cap_brush_cache(w);
    bw_cap_virtual_channel(w);
    bw_cap_input(w);
    bw_cap_sound(w);
    bw_cap_font(w);
    bw_cap_glyph_cache(w);
    bw_cap_multifragment(w);
    bw_cap_large_pointer(w);
}

int XbRdp_BuildConfirmActivePdu(uint8_t *dst,
                                int dst_size,
                                uint16_t initiator,
                                uint16_t channel_id,
                                uint32_t share_id,
                                uint16_t width,
                                uint16_t height,
                                uint16_t depth)
{
    ByteWriter w;
    int tpkt_len_pos;
    int mcs_len_pos;
    int user_data_start;
    int share_len_pos;
    int combined_caps_len_pos;
    int caps_start;
    int caps_len;

    bw_init(&w, dst, dst_size);
    bw_tpkt_x224_mcs_send(&w, initiator, channel_id,
                          &tpkt_len_pos, &mcs_len_pos, &user_data_start);

    share_len_pos = w.offset;
    bw_u16_le(&w, 0);
    bw_u16_le(&w, (uint16_t)(PDUTYPE_CONFIRMACTIVEPDU | 0x10u));
    bw_u16_le(&w, share_source_id(initiator));

    bw_u32_le(&w, share_id);
    bw_u16_le(&w, RDP_SHARE_USER_ID);
    bw_u16_le(&w, RDP_SOURCE_LEN);
    combined_caps_len_pos = w.offset;
    bw_u16_le(&w, 0);
    bw_bytes(&w, (const uint8_t *)RDP_SOURCE, 5);
    bw_u8(&w, 0);

    caps_start = w.offset;
    bw_u16_le(&w, 17);
    bw_u16_le(&w, 0);
    bw_confirm_caps(&w, width, height, depth);
    caps_len = w.offset - caps_start;

    if (!w.ok || caps_len > 0xFFFF || w.offset - user_data_start > 0xFFFF) {
        return -1;
    }

    write_u16_le_at(w.data, combined_caps_len_pos, (uint16_t)caps_len);
    write_u16_le_at(w.data, share_len_pos, (uint16_t)(w.offset - user_data_start));
    return bw_finish_tpkt_x224_mcs_send(&w, tpkt_len_pos, mcs_len_pos, user_data_start);
}

static int build_share_data_pdu(uint8_t *dst,
                                int dst_size,
                                uint16_t initiator,
                                uint16_t channel_id,
                                uint32_t share_id,
                                uint8_t pdu_type2,
                                const uint8_t *payload,
                                int payload_len)
{
    ByteWriter w;
    int tpkt_len_pos;
    int mcs_len_pos;
    int user_data_start;

    if (payload_len < 0 || payload_len > 0x7FFF) {
        return -1;
    }

    bw_init(&w, dst, dst_size);
    bw_tpkt_x224_mcs_send(&w, initiator, channel_id,
                          &tpkt_len_pos, &mcs_len_pos, &user_data_start);

    bw_u16_le(&w, (uint16_t)(18 + payload_len));
    bw_u16_le(&w, (uint16_t)(PDUTYPE_DATAPDU | 0x10u));
    bw_u16_le(&w, share_source_id(initiator));
    bw_u32_le(&w, share_id);
    bw_u8(&w, 0);
    bw_u8(&w, 1);
    bw_u16_le(&w, (uint16_t)(payload_len + 4));
    bw_u8(&w, pdu_type2);
    bw_u8(&w, 0);
    bw_u16_le(&w, 0);
    bw_bytes(&w, payload, payload_len);

    return bw_finish_tpkt_x224_mcs_send(&w, tpkt_len_pos, mcs_len_pos, user_data_start);
}

int XbRdp_BuildSynchronizePdu(uint8_t *dst,
                              int dst_size,
                              uint16_t initiator,
                              uint16_t channel_id,
                              uint32_t share_id)
{
    uint8_t payload[4];

    payload[0] = 1;
    payload[1] = 0;
    payload[2] = (uint8_t)RDP_SHARE_USER_ID;
    payload[3] = (uint8_t)(RDP_SHARE_USER_ID >> 8);
    return build_share_data_pdu(dst, dst_size, initiator, channel_id, share_id,
                                PDUTYPE2_SYNCHRONIZE, payload, sizeof(payload));
}

int XbRdp_BuildControlPdu(uint8_t *dst,
                          int dst_size,
                          uint16_t initiator,
                          uint16_t channel_id,
                          uint32_t share_id,
                          uint16_t action)
{
    uint8_t payload[8];

    payload[0] = (uint8_t)action;
    payload[1] = (uint8_t)(action >> 8);
    memset(payload + 2, 0, 6);
    return build_share_data_pdu(dst, dst_size, initiator, channel_id, share_id,
                                PDUTYPE2_CONTROL, payload, sizeof(payload));
}

int XbRdp_BuildFontListPdu(uint8_t *dst,
                           int dst_size,
                           uint16_t initiator,
                           uint16_t channel_id,
                           uint32_t share_id,
                           uint16_t sequence)
{
    uint8_t payload[8];

    memset(payload, 0, sizeof(payload));
    payload[4] = (uint8_t)sequence;
    payload[5] = (uint8_t)(sequence >> 8);
    payload[6] = 0x32;
    payload[7] = 0;
    return build_share_data_pdu(dst, dst_size, initiator, channel_id, share_id,
                                PDUTYPE2_FONTLIST, payload, sizeof(payload));
}

int XbRdp_BuildPersistentKeyListPdu(uint8_t *dst,
                                    int dst_size,
                                    uint16_t initiator,
                                    uint16_t channel_id,
                                    uint32_t share_id)
{
    uint8_t payload[24];

    memset(payload, 0, sizeof(payload));
    payload[20] = 0x03;
    return build_share_data_pdu(dst, dst_size, initiator, channel_id, share_id,
                                PDUTYPE2_BITMAPCACHE_PERSISTENT_LIST, payload, sizeof(payload));
}

int XbRdp_BuildInputSynchronizePdu(uint8_t *dst,
                                   int dst_size,
                                   uint16_t initiator,
                                   uint16_t channel_id,
                                   uint32_t share_id,
                                   uint16_t toggle_flags)
{
    uint8_t payload[16];

    memset(payload, 0, sizeof(payload));
    payload[0] = 1;
    payload[1] = 0;
    payload[10] = (uint8_t)toggle_flags;
    payload[11] = (uint8_t)(toggle_flags >> 8);
    return build_share_data_pdu(dst, dst_size, initiator, channel_id, share_id,
                                PDUTYPE2_INPUT, payload, sizeof(payload));
}

int XbRdp_BuildPointerEventPdu(uint8_t *dst,
                               int dst_size,
                               uint16_t initiator,
                               uint16_t channel_id,
                               uint32_t share_id,
                               uint16_t pointer_flags,
                               uint16_t x,
                               uint16_t y)
{
    uint8_t payload[16];

    memset(payload, 0, sizeof(payload));
    payload[0] = 1;
    payload[1] = 0;
    payload[8] = (uint8_t)RDP_INPUT_MOUSE;
    payload[9] = (uint8_t)(RDP_INPUT_MOUSE >> 8);
    payload[10] = (uint8_t)pointer_flags;
    payload[11] = (uint8_t)(pointer_flags >> 8);
    payload[12] = (uint8_t)x;
    payload[13] = (uint8_t)(x >> 8);
    payload[14] = (uint8_t)y;
    payload[15] = (uint8_t)(y >> 8);
    return build_share_data_pdu(dst, dst_size, initiator, channel_id, share_id,
                                PDUTYPE2_INPUT, payload, sizeof(payload));
}

int XbRdp_BuildKeyboardEventPdu(uint8_t *dst,
                                int dst_size,
                                uint16_t initiator,
                                uint16_t channel_id,
                                uint32_t share_id,
                                uint16_t keyboard_flags,
                                uint16_t key_code)
{
    uint8_t payload[16];

    memset(payload, 0, sizeof(payload));
    payload[0] = 1;
    payload[1] = 0;
    payload[8] = (uint8_t)RDP_INPUT_SCANCODE;
    payload[9] = (uint8_t)(RDP_INPUT_SCANCODE >> 8);
    payload[10] = (uint8_t)keyboard_flags;
    payload[11] = (uint8_t)(keyboard_flags >> 8);
    payload[12] = (uint8_t)key_code;
    payload[13] = (uint8_t)(key_code >> 8);
    return build_share_data_pdu(dst, dst_size, initiator, channel_id, share_id,
                                PDUTYPE2_INPUT, payload, sizeof(payload));
}

int XbRdp_BuildClientWindowStatusPdu(uint8_t *dst,
                                     int dst_size,
                                     uint16_t initiator,
                                     uint16_t channel_id,
                                     uint32_t share_id,
                                     uint16_t width,
                                     uint16_t height)
{
    uint8_t payload[12];

    memset(payload, 0, sizeof(payload));
    payload[0] = 1;
    payload[8] = (uint8_t)width;
    payload[9] = (uint8_t)(width >> 8);
    payload[10] = (uint8_t)height;
    payload[11] = (uint8_t)(height >> 8);
    return build_share_data_pdu(dst, dst_size, initiator, channel_id, share_id,
                                PDUTYPE2_CLIENT_WINDOW_STATUS, payload, sizeof(payload));
}

int XbRdp_BuildSuppressOutputPdu(uint8_t *dst,
                                 int dst_size,
                                 uint16_t initiator,
                                 uint16_t channel_id,
                                 uint32_t share_id)
{
    uint8_t payload[4];

    memset(payload, 0, sizeof(payload));
    return build_share_data_pdu(dst, dst_size, initiator, channel_id, share_id,
                                PDUTYPE2_CLIENT_WINDOW_STATUS, payload, sizeof(payload));
}

int XbRdp_BuildRefreshRectPdu(uint8_t *dst,
                              int dst_size,
                              uint16_t initiator,
                              uint16_t channel_id,
                              uint32_t share_id,
                              uint16_t width,
                              uint16_t height)
{
    uint8_t payload[12];
    uint16_t right = width == 0 ? 0 : (uint16_t)(width - 1);
    uint16_t bottom = height == 0 ? 0 : (uint16_t)(height - 1);

    memset(payload, 0, sizeof(payload));
    payload[0] = 1;
    payload[8] = (uint8_t)right;
    payload[9] = (uint8_t)(right >> 8);
    payload[10] = (uint8_t)bottom;
    payload[11] = (uint8_t)(bottom >> 8);
    return build_share_data_pdu(dst, dst_size, initiator, channel_id, share_id,
                                PDUTYPE2_REFRESH_RECT, payload, sizeof(payload));
}

static bool parse_tpkt_x224(const uint8_t *packet, int packet_len, int *offset)
{
    if (packet == NULL ||
        packet_len < 8 ||
        packet[0] != 0x03 ||
        packet[1] != 0x00 ||
        read_u16_be(packet + 2) != packet_len ||
        packet[4] != 0x02 ||
        packet[5] != X224_TPDU_DATA ||
        packet[6] != 0x80) {
        return false;
    }

    *offset = 7;
    return true;
}

static int parse_per_length(const uint8_t *packet, int packet_len, int *offset)
{
    int length;

    if (*offset >= packet_len) {
        return -1;
    }

    length = packet[(*offset)++];
    if ((length & 0x80) != 0) {
        if (*offset >= packet_len) {
            return -1;
        }
        length = ((length & 0x7F) << 8) | packet[(*offset)++];
    }
    return length;
}

static bool locate_share_user_data(const uint8_t *packet,
                                   int packet_len,
                                   const uint8_t **user_data,
                                   int *user_data_len)
{
    int offset;
    uint8_t opcode;
    int length;

    if (!parse_tpkt_x224(packet, packet_len, &offset)) {
        return false;
    }

    opcode = packet[offset++];
    if ((opcode >> 2) != MCS_SDIN || packet_len - offset < 6) {
        return false;
    }

    offset += 2;
    offset += 2;
    offset += 1;
    length = parse_per_length(packet, packet_len, &offset);
    if (length < 0 || length > packet_len - offset) {
        return false;
    }

    if (user_data != NULL) {
        *user_data = packet + offset;
    }
    if (user_data_len != NULL) {
        *user_data_len = length;
    }
    return true;
}

static bool rle_read_u8(const uint8_t *src, int src_len, int *offset, uint8_t *value)
{
    if (*offset >= src_len) {
        return false;
    }
    *value = src[(*offset)++];
    return true;
}

static bool rle_read_u16(const uint8_t *src, int src_len, int *offset, uint16_t *value)
{
    if (src_len - *offset < 2) {
        return false;
    }
    *value = read_u16_le(src + *offset);
    *offset += 2;
    return true;
}

static bool rle16_next_pixel(int width,
                             int *remaining_height,
                             int *x,
                             int *line,
                             int *prevline)
{
    if (*x >= width) {
        if (*remaining_height <= 0) {
            return false;
        }
        *x = 0;
        --(*remaining_height);
        *prevline = *line;
        *line = *remaining_height * width;
    }
    return true;
}

static bool rle16_decompress(const uint8_t *src,
                             int src_len,
                             int width,
                             int height,
                             uint16_t *dst,
                             int dst_pixels)
{
    int offset = 0;
    uint8_t last_opcode = 0xFFu;
    bool insert_mix = false;
    int x = width;
    int remaining_height = height;
    int prevline = -1;
    int line = -1;
    uint16_t colour1 = 0;
    uint16_t colour2 = 0;
    uint16_t mix = 0xFFFFu;
    bool bicolour = false;

    if (src == NULL ||
        dst == NULL ||
        width <= 0 ||
        height <= 0 ||
        width * height > dst_pixels) {
        return false;
    }
    memset(dst, 0, (size_t)(width * height) * sizeof(uint16_t));

    while (offset < src_len) {
        uint8_t code;
        uint8_t opcode;
        uint16_t count;
        uint16_t extra_offset;
        bool is_fill_or_mix;
        uint8_t mask = 0;
        uint8_t fom_mask = 0;
        uint8_t mixmask = 0;

        if (!rle_read_u8(src, src_len, &offset, &code)) {
            return false;
        }
        opcode = (uint8_t)(code >> 4);

        if (opcode == 0x0C || opcode == 0x0D || opcode == 0x0E) {
            opcode = (uint8_t)(opcode - 6);
            count = (uint16_t)(code & 0x0Fu);
            extra_offset = 16;
        } else if (opcode == 0x0F) {
            opcode = (uint8_t)(code & 0x0Fu);
            if (opcode < 9) {
                if (!rle_read_u16(src, src_len, &offset, &count)) {
                    return false;
                }
            } else if (opcode < 0x0B) {
                count = 8;
            } else {
                count = 1;
            }
            extra_offset = 0;
        } else {
            opcode = (uint8_t)(opcode >> 1);
            count = (uint16_t)(code & 0x1Fu);
            extra_offset = 32;
        }

        if (extra_offset != 0) {
            is_fill_or_mix = (opcode == 2 || opcode == 7);
            if (count == 0) {
                uint8_t extra_count;
                if (!rle_read_u8(src, src_len, &offset, &extra_count)) {
                    return false;
                }
                count = (uint16_t)(extra_count + (is_fill_or_mix ? 1 : extra_offset));
            } else if (is_fill_or_mix) {
                count = (uint16_t)(count << 3);
            }
        }

        switch (opcode) {
            case 0:
                if (last_opcode == opcode && !(x == width && prevline < 0)) {
                    insert_mix = true;
                }
                break;
            case 3:
                if (!rle_read_u16(src, src_len, &offset, &colour2)) {
                    return false;
                }
                break;
            case 6:
            case 7:
                if (!rle_read_u16(src, src_len, &offset, &mix)) {
                    return false;
                }
                opcode = (uint8_t)(opcode - 5);
                break;
            case 8:
                if (!rle_read_u16(src, src_len, &offset, &colour1) ||
                    !rle_read_u16(src, src_len, &offset, &colour2)) {
                    return false;
                }
                break;
            case 9:
                mask = 0x03u;
                opcode = 2;
                fom_mask = 3;
                break;
            case 0x0A:
                mask = 0x05u;
                opcode = 2;
                fom_mask = 5;
                break;
            default:
                break;
        }
        last_opcode = opcode;

        while (count > 0) {
            if (!rle16_next_pixel(width, &remaining_height, &x, &line, &prevline)) {
                return false;
            }

            switch (opcode) {
                case 0:
                    if (insert_mix) {
                        uint16_t v = prevline >= 0 ? (uint16_t)(dst[prevline + x] ^ mix) : mix;
                        dst[line + x] = v;
                        insert_mix = false;
                        --count;
                        ++x;
                    } else {
                        dst[line + x] = prevline >= 0 ? dst[prevline + x] : 0;
                        --count;
                        ++x;
                    }
                    break;
                case 1:
                    dst[line + x] = prevline >= 0 ? (uint16_t)(dst[prevline + x] ^ mix) : mix;
                    --count;
                    ++x;
                    break;
                case 2:
                    mixmask = (uint8_t)(mixmask << 1);
                    if (mixmask == 0) {
                        if (fom_mask != 0) {
                            mask = fom_mask;
                        } else if (!rle_read_u8(src, src_len, &offset, &mask)) {
                            return false;
                        }
                        mixmask = 1;
                    }
                    if ((mask & mixmask) != 0) {
                        dst[line + x] = prevline >= 0 ? (uint16_t)(dst[prevline + x] ^ mix) : mix;
                    } else {
                        dst[line + x] = prevline >= 0 ? dst[prevline + x] : 0;
                    }
                    --count;
                    ++x;
                    break;
                case 3:
                    dst[line + x] = colour2;
                    --count;
                    ++x;
                    break;
                case 4: {
                    uint16_t value;
                    if (!rle_read_u16(src, src_len, &offset, &value)) {
                        return false;
                    }
                    dst[line + x] = value;
                    --count;
                    ++x;
                    break;
                }
                case 8:
                    if (bicolour) {
                        dst[line + x] = colour2;
                        bicolour = false;
                    } else {
                        dst[line + x] = colour1;
                        bicolour = true;
                        ++count;
                    }
                    --count;
                    ++x;
                    break;
                case 0x0D:
                    dst[line + x] = 0xFFFFu;
                    --count;
                    ++x;
                    break;
                case 0x0E:
                    dst[line + x] = 0;
                    --count;
                    ++x;
                    break;
                default:
                    return false;
            }
        }
    }

    return true;
}

static bool parse_bitmap_update_data(const uint8_t *data,
                                     int length,
                                     uint32_t *framebuffer,
                                     int framebuffer_width,
                                     int framebuffer_height,
                                     XbRdpServerPduInfo *info)
{
    int offset = 0;
    uint16_t rect_count;
    DWORD decode_start;
    bool ok;

    if (length < 4 || read_u16_le(data) != UPDATETYPE_BITMAP) {
        return false;
    }

    rect_count = read_u16_le(data + 2);
    offset = 4;
    if (info != NULL) {
        info->update_type = UPDATETYPE_BITMAP;
        info->bitmap_rect_count = rect_count;
    }

    decode_start = GetTickCount();
    ok = parse_bitmap_rectangles_data(data,
                                      length,
                                      offset,
                                      rect_count,
                                      framebuffer,
                                      framebuffer_width,
                                      framebuffer_height,
                                      info);
    record_bitmap_decode_ms(info, (unsigned long)(GetTickCount() - decode_start));
    return ok;
}

static int pointer_row_bytes(int width, int bpp)
{
    if (width <= 0 || bpp <= 0) {
        return 0;
    }
    return ((width * bpp + 15) / 16) * 2;
}

static uint32_t pointer_read_xor_pixel(const uint8_t *row, int x, int bpp)
{
    if (bpp == 32) {
        const uint8_t *p = row + x * 4;
        uint8_t a = p[3] != 0 ? p[3] : 255;
        return ((uint32_t)a << 24) | ((uint32_t)p[2] << 16) |
               ((uint32_t)p[1] << 8) | p[0];
    }
    if (bpp == 24) {
        const uint8_t *p = row + x * 3;
        return 0xFF000000u | ((uint32_t)p[2] << 16) |
               ((uint32_t)p[1] << 8) | p[0];
    }
    if (bpp == 16 || bpp == 15) {
        uint16_t pixel = read_u16_le(row + x * 2);
        uint32_t r;
        uint32_t g;
        uint32_t b;
        if (bpp == 15) {
            r = ((pixel >> 10) & 0x1Fu) * 255u / 31u;
            g = ((pixel >> 5) & 0x1Fu) * 255u / 31u;
            b = (pixel & 0x1Fu) * 255u / 31u;
        } else {
            r = ((pixel >> 11) & 0x1Fu) * 255u / 31u;
            g = ((pixel >> 5) & 0x3Fu) * 255u / 63u;
            b = (pixel & 0x1Fu) * 255u / 31u;
        }
        return 0xFF000000u | (r << 16) | (g << 8) | b;
    }
    if (bpp == 8) {
        uint8_t v = row[x];
        return 0xFF000000u | ((uint32_t)v << 16) | ((uint32_t)v << 8) | v;
    }
    if (bpp == 1) {
        uint8_t bit = (uint8_t)(0x80u >> (x & 7));
        uint8_t v = (row[x >> 3] & bit) != 0 ? 255 : 0;
        return 0xFF000000u | ((uint32_t)v << 16) | ((uint32_t)v << 8) | v;
    }
    return 0xFFFFFFFFu;
}

static int infer_pointer_xor_bpp(uint16_t width, uint16_t height, uint16_t length)
{
    static const int candidates[] = { 32, 24, 16, 15, 8, 1 };

    for (int i = 0; i < (int)(sizeof(candidates) / sizeof(candidates[0])); ++i) {
        int bpp = candidates[i];
        int row_bytes = pointer_row_bytes(width, bpp);
        if (row_bytes > 0 && row_bytes * (int)height <= (int)length) {
            return bpp;
        }
    }
    return 0;
}

static bool decode_pointer_shape(const uint8_t *data,
                                 int length,
                                 int offset,
                                 bool has_xor_bpp,
                                 XbRdpServerPduInfo *info)
{
    uint16_t xor_bpp = 0;
    uint16_t cache_index;
    uint16_t hot_x;
    uint16_t hot_y;
    uint16_t width;
    uint16_t height;
    uint16_t and_len;
    uint16_t xor_len;
    int pos;
    int xor_row_bytes;
    int and_row_bytes;
    const uint8_t *xor_data;
    const uint8_t *and_data;

    if (info == NULL || length - offset < (has_xor_bpp ? 16 : 14)) {
        return false;
    }

    if (has_xor_bpp) {
        xor_bpp = read_u16_le(data + offset);
        offset += 2;
    }

    cache_index = read_u16_le(data + offset);
    hot_x = read_u16_le(data + offset + 2);
    hot_y = read_u16_le(data + offset + 4);
    width = read_u16_le(data + offset + 6);
    height = read_u16_le(data + offset + 8);
    and_len = read_u16_le(data + offset + 10);
    xor_len = read_u16_le(data + offset + 12);
    pos = offset + 14;

    info->pointer_cache_index = cache_index;
    info->pointer_hot_x = hot_x;
    info->pointer_hot_y = hot_y;
    info->pointer_width = width;
    info->pointer_height = height;
    info->pointer_visible = 1;

    if (width == 0 || height == 0 ||
        width > XBRDP_POINTER_MAX_WIDTH ||
        height > XBRDP_POINTER_MAX_HEIGHT ||
        xor_len > length - pos ||
        and_len > length - pos - xor_len) {
        return false;
    }

    if (xor_bpp == 0) {
        xor_bpp = (uint16_t)infer_pointer_xor_bpp(width, height, xor_len);
    }
    xor_row_bytes = pointer_row_bytes(width, xor_bpp);
    and_row_bytes = pointer_row_bytes(width, 1);
    if (xor_row_bytes <= 0 ||
        xor_row_bytes * (int)height > xor_len ||
        and_row_bytes * (int)height > and_len) {
        return false;
    }

    xor_data = data + pos;
    and_data = data + pos + xor_len;
    memset(&decoded_pointer_image, 0, sizeof(decoded_pointer_image));
    decoded_pointer_image.valid = 1;
    decoded_pointer_image.visible = 1;
    decoded_pointer_image.cache_index = cache_index;
    decoded_pointer_image.width = width;
    decoded_pointer_image.height = height;
    decoded_pointer_image.hot_x = hot_x;
    decoded_pointer_image.hot_y = hot_y;

    for (int y = 0; y < (int)height; ++y) {
        int src_y = (int)height - 1 - y;
        const uint8_t *xor_row = xor_data + src_y * xor_row_bytes;
        const uint8_t *and_row = and_data + src_y * and_row_bytes;
        for (int x = 0; x < (int)width; ++x) {
            uint32_t pixel = pointer_read_xor_pixel(xor_row, x, xor_bpp);
            uint8_t and_bit = (and_row[x >> 3] & (uint8_t)(0x80u >> (x & 7))) != 0;
            if (and_bit && (pixel & 0x00FFFFFFu) == 0) {
                pixel = 0;
            }
            decoded_pointer_image.pixels[y * XBRDP_POINTER_MAX_WIDTH + x] = pixel;
        }
    }

    decoded_pointer_image_ready = 1;
    info->pointer_has_image = 1;
    return true;
}

static bool parse_pointer_update_data(const uint8_t *data,
                                      int length,
                                      uint8_t fastpath_update_code,
                                      XbRdpServerPduInfo *info)
{
    uint16_t pointer_type;
    int offset;
    bool is_fastpath = fastpath_update_code != 0;

    if (data == NULL || info == NULL) {
        return false;
    }

    info->update_type = UPDATETYPE_POINTER;
    if (is_fastpath) {
        pointer_type = fastpath_update_code;
        offset = 0;
    } else {
        if (length < 6 || read_u16_le(data) != UPDATETYPE_POINTER) {
            return false;
        }
        pointer_type = read_u16_le(data + 2);
        offset = 6;
    }

    info->pointer_update_type = pointer_type;
    if (is_fastpath) {
        switch (pointer_type) {
            case FASTPATH_UPDATETYPE_PTR_NULL:
                info->pointer_visible = 0;
                return true;
            case FASTPATH_UPDATETYPE_PTR_DEFAULT:
                info->pointer_visible = 1;
                return true;
            case FASTPATH_UPDATETYPE_PTR_POSITION:
                if (length - offset < 4) {
                    return false;
                }
                info->pointer_x = read_u16_le(data + offset);
                info->pointer_y = read_u16_le(data + offset + 2);
                info->pointer_visible = 1;
                return true;
            case FASTPATH_UPDATETYPE_COLOR:
                return decode_pointer_shape(data, length, offset, false, info);
            case FASTPATH_UPDATETYPE_CACHED:
                if (length - offset < 2) {
                    return false;
                }
                info->pointer_cache_index = read_u16_le(data + offset);
                info->pointer_visible = 1;
                return true;
            case FASTPATH_UPDATETYPE_POINTER:
                return decode_pointer_shape(data, length, offset, true, info);
            default:
                return false;
        }
    }

    switch (pointer_type) {
        case PTRMSGTYPE_SYSTEM:
            if (length - offset < 4) {
                return false;
            }
            info->pointer_system_type = read_u32_le(data + offset);
            info->pointer_visible = info->pointer_system_type != SYSPTR_NULL ? 1 : 0;
            return true;
        case PTRMSGTYPE_POSITION:
            if (length - offset < 4) {
                return false;
            }
            info->pointer_x = read_u16_le(data + offset);
            info->pointer_y = read_u16_le(data + offset + 2);
            info->pointer_visible = 1;
            return true;
        case PTRMSGTYPE_COLOR:
            return decode_pointer_shape(data, length, offset, false, info);
        case PTRMSGTYPE_CACHED:
            if (length - offset < 2) {
                return false;
            }
            info->pointer_cache_index = read_u16_le(data + offset);
            info->pointer_visible = 1;
            return true;
        case PTRMSGTYPE_POINTER:
            return decode_pointer_shape(data, length, offset, true, info);
        default:
            return false;
    }
}

static void blit_rgb565_words_to_framebuffer(const uint16_t *src,
                                             int src_width,
                                             int src_height,
                                             bool bottom_up,
                                             int dst_left,
                                             int dst_top,
                                             int draw_width,
                                             int draw_height,
                                             uint32_t *framebuffer,
                                             int framebuffer_width,
                                             int framebuffer_height)
{
    int x0;
    int y0;
    int x1;
    int y1;

    if (src == NULL ||
        framebuffer == NULL ||
        src_width <= 0 ||
        src_height <= 0 ||
        draw_width <= 0 ||
        draw_height <= 0 ||
        framebuffer_width <= 0 ||
        framebuffer_height <= 0) {
        return;
    }

    x0 = dst_left < 0 ? 0 : dst_left;
    y0 = dst_top < 0 ? 0 : dst_top;
    x1 = dst_left + draw_width;
    y1 = dst_top + draw_height;
    if (x1 > framebuffer_width) {
        x1 = framebuffer_width;
    }
    if (y1 > framebuffer_height) {
        y1 = framebuffer_height;
    }
    if (x0 >= x1 || y0 >= y1) {
        return;
    }

    rgb565_to_argb_lut_init();
    for (int dst_y = y0; dst_y < y1; ++dst_y) {
        int rel_y = dst_y - dst_top;
        int src_y = bottom_up ? src_height - 1 - rel_y : rel_y;
        const uint16_t *src_row = src + src_y * src_width + (x0 - dst_left);
        uint32_t *dst = framebuffer + dst_y * framebuffer_width + x0;
        int count = x1 - x0;

        blit_rgb565_words_row(dst, src_row, count);
    }
}

static void blit_rgb565_bytes_to_framebuffer(const uint8_t *src,
                                             int src_width,
                                             int src_height,
                                             bool bottom_up,
                                             int dst_left,
                                             int dst_top,
                                             int draw_width,
                                             int draw_height,
                                             uint32_t *framebuffer,
                                             int framebuffer_width,
                                             int framebuffer_height)
{
    int x0;
    int y0;
    int x1;
    int y1;
    int row_bytes;

    if (src == NULL ||
        framebuffer == NULL ||
        src_width <= 0 ||
        src_height <= 0 ||
        draw_width <= 0 ||
        draw_height <= 0 ||
        framebuffer_width <= 0 ||
        framebuffer_height <= 0) {
        return;
    }

    x0 = dst_left < 0 ? 0 : dst_left;
    y0 = dst_top < 0 ? 0 : dst_top;
    x1 = dst_left + draw_width;
    y1 = dst_top + draw_height;
    if (x1 > framebuffer_width) {
        x1 = framebuffer_width;
    }
    if (y1 > framebuffer_height) {
        y1 = framebuffer_height;
    }
    if (x0 >= x1 || y0 >= y1) {
        return;
    }

    rgb565_to_argb_lut_init();
    row_bytes = src_width * 2;
    for (int dst_y = y0; dst_y < y1; ++dst_y) {
        int rel_y = dst_y - dst_top;
        int src_y = bottom_up ? src_height - 1 - rel_y : rel_y;
        const uint8_t *src_row = src + src_y * row_bytes + (x0 - dst_left) * 2;
        uint32_t *dst = framebuffer + dst_y * framebuffer_width + x0;
        int count = x1 - x0;

        blit_rgb565_bytes_row(dst, src_row, count);
    }
}

static void record_bitmap_dirty_rect(XbRdpServerPduInfo *info,
                                     int dst_left,
                                     int dst_top,
                                     int draw_width,
                                     int draw_height,
                                     int framebuffer_width,
                                     int framebuffer_height)
{
    int x0;
    int y0;
    int x1;
    int y1;

    if (info == NULL ||
        draw_width <= 0 ||
        draw_height <= 0 ||
        framebuffer_width <= 0 ||
        framebuffer_height <= 0) {
        return;
    }

    x0 = dst_left < 0 ? 0 : dst_left;
    y0 = dst_top < 0 ? 0 : dst_top;
    x1 = dst_left + draw_width;
    y1 = dst_top + draw_height;
    if (x1 > framebuffer_width) {
        x1 = framebuffer_width;
    }
    if (y1 > framebuffer_height) {
        y1 = framebuffer_height;
    }
    if (x0 >= x1 || y0 >= y1) {
        return;
    }

    if (!info->bitmap_has_dirty_rect) {
        info->bitmap_dirty_left = (uint16_t)x0;
        info->bitmap_dirty_top = (uint16_t)y0;
        info->bitmap_dirty_right = (uint16_t)(x1 - 1);
        info->bitmap_dirty_bottom = (uint16_t)(y1 - 1);
        info->bitmap_has_dirty_rect = 1;
        return;
    }

    if (x0 < info->bitmap_dirty_left) {
        info->bitmap_dirty_left = (uint16_t)x0;
    }
    if (y0 < info->bitmap_dirty_top) {
        info->bitmap_dirty_top = (uint16_t)y0;
    }
    if (x1 - 1 > info->bitmap_dirty_right) {
        info->bitmap_dirty_right = (uint16_t)(x1 - 1);
    }
    if (y1 - 1 > info->bitmap_dirty_bottom) {
        info->bitmap_dirty_bottom = (uint16_t)(y1 - 1);
    }
}

static void record_bitmap_decode_ms(XbRdpServerPduInfo *info,
                                    unsigned long elapsed_ms)
{
    unsigned long total;

    if (info == NULL) {
        return;
    }

    total = (unsigned long)info->bitmap_decode_ms + elapsed_ms;
    info->bitmap_decode_ms = total > 0xFFFFul ? 0xFFFFu : (uint16_t)total;
}

static bool parse_bitmap_rectangles_data(const uint8_t *data,
                                         int length,
                                         int offset,
                                         uint16_t rect_count,
                                         uint32_t *framebuffer,
                                         int framebuffer_width,
                                         int framebuffer_height,
                                         XbRdpServerPduInfo *info)
{
    for (uint16_t i = 0; i < rect_count; ++i) {
        uint16_t left;
        uint16_t top;
        uint16_t right;
        uint16_t bottom;
        uint16_t width;
        uint16_t height;
        uint16_t bpp;
        uint16_t flags;
        uint16_t bitmap_len;
        const uint8_t *bitmap;

        if (length - offset < 18) {
            return false;
        }

        left = read_u16_le(data + offset);
        top = read_u16_le(data + offset + 2);
        right = read_u16_le(data + offset + 4);
        bottom = read_u16_le(data + offset + 6);
        width = read_u16_le(data + offset + 8);
        height = read_u16_le(data + offset + 10);
        bpp = read_u16_le(data + offset + 12);
        flags = read_u16_le(data + offset + 14);
        bitmap_len = read_u16_le(data + offset + 16);
        offset += 18;

        if (bitmap_len > length - offset) {
            return false;
        }
        bitmap = data + offset;

        if (info != NULL && i == 0) {
            info->bitmap_first_bpp = bpp;
            info->bitmap_first_left = left;
            info->bitmap_first_top = top;
            info->bitmap_first_width = width;
            info->bitmap_first_height = height;
        }

        if ((flags & BITMAP_COMPRESSION) != 0) {
            if (info != NULL) {
                ++info->bitmap_compressed_count;
            }

            if (framebuffer != NULL &&
                bpp == 16 &&
                framebuffer_width > 0 &&
                framebuffer_height > 0 &&
                width > 0 &&
                height > 0 &&
                (int)width * (int)height <= RLE16_MAX_PIXELS &&
                rle16_decompress(bitmap,
                                 bitmap_len,
                                 width,
                                 height,
                                 rle16_pixels,
                                 RLE16_MAX_PIXELS)) {
                int rect_w = (int)right - (int)left + 1;
                int rect_h = (int)bottom - (int)top + 1;
                int draw_w = rect_w < (int)width ? rect_w : (int)width;
                int draw_h = rect_h < (int)height ? rect_h : (int)height;

                if (info != NULL) {
                    ++info->bitmap_uncompressed_count;
                }

                record_bitmap_dirty_rect(info,
                                         left,
                                         top,
                                         draw_w,
                                         draw_h,
                                         framebuffer_width,
                                         framebuffer_height);
                blit_rgb565_words_to_framebuffer(rle16_pixels,
                                                 width,
                                                 height,
                                                 false,
                                                 left,
                                                 top,
                                                 draw_w,
                                                 draw_h,
                                                 framebuffer,
                                                 framebuffer_width,
                                                 framebuffer_height);
            }
        } else {
            if (info != NULL) {
                ++info->bitmap_uncompressed_count;
            }

            if (framebuffer != NULL && bpp == 16 && framebuffer_width > 0 && framebuffer_height > 0) {
                int rect_w = (int)right - (int)left + 1;
                int rect_h = (int)bottom - (int)top + 1;
                int draw_w = rect_w < (int)width ? rect_w : (int)width;
                int draw_h = rect_h < (int)height ? rect_h : (int)height;
                int row_bytes = (int)width * 2;

                if (draw_w > 0 && draw_h > 0 && bitmap_len >= row_bytes * (int)height) {
                    record_bitmap_dirty_rect(info,
                                             left,
                                             top,
                                             draw_w,
                                             draw_h,
                                             framebuffer_width,
                                             framebuffer_height);
                    blit_rgb565_bytes_to_framebuffer(bitmap,
                                                     width,
                                                     height,
                                                     true,
                                                     left,
                                                     top,
                                                     draw_w,
                                                     draw_h,
                                                     framebuffer,
                                                     framebuffer_width,
                                                     framebuffer_height);
                }
            }
        }

        offset += bitmap_len;
    }

    return true;
}

int XbRdp_ApplyBitmapUpdatePdu(const uint8_t *packet,
                               int packet_len,
                               uint32_t *framebuffer,
                               int framebuffer_width,
                               int framebuffer_height,
                               XbRdpServerPduInfo *info)
{
    const uint8_t *user_data = NULL;
    int user_data_len = 0;
    int offset = 0;

    if (!locate_share_user_data(packet, packet_len, &user_data, &user_data_len) ||
        !classify_share_control(user_data, user_data_len, 0, 0, info) ||
        info == NULL ||
        info->data_pdu_type2 != PDUTYPE2_UPDATE ||
        user_data_len < 18) {
        return 0;
    }

    offset = 18;
    if (user_data_len - offset >= 2 &&
        read_u16_le(user_data + offset) == UPDATETYPE_POINTER) {
        return parse_pointer_update_data(user_data + offset,
                                         user_data_len - offset,
                                         0,
                                         info) ? 1 : 0;
    }

    return parse_bitmap_update_data(user_data + offset,
                                    user_data_len - offset,
                                    framebuffer,
                                    framebuffer_width,
                                    framebuffer_height,
                                    info) ? 1 : 0;
}

int XbRdp_ApplyFastPathOutputPdu(const uint8_t *packet,
                                 int packet_len,
                                 uint32_t *framebuffer,
                                 int framebuffer_width,
                                 int framebuffer_height,
                                 XbRdpServerPduInfo *info)
{
    int offset = 0;
    int declared_len;
    uint8_t fp_header;
    uint8_t flags;
    bool saw_update = false;

    XbRdpServerPduInfo_Init(info);
    if (packet == NULL || packet_len < 3) {
        return 0;
    }

    fp_header = packet[offset++];
    if ((fp_header & 0x03u) != FASTPATH_OUTPUT_ACTION_FASTPATH) {
        return 0;
    }

    flags = (uint8_t)(fp_header >> 4);
    if ((flags & FASTPATH_OUTPUT_ENCRYPTED) != 0u) {
        return 0;
    }

    declared_len = packet[offset++];
    if ((declared_len & 0x80) != 0) {
        if (offset >= packet_len) {
            return 0;
        }
        declared_len = ((declared_len & 0x7F) << 8) | packet[offset++];
    }
    if (declared_len < offset || declared_len > packet_len) {
        return 0;
    }
    if (info != NULL) {
        info->kind = XBRDP_SERVER_PDU_DATA;
        info->data_pdu_type2 = 0xFFu;
        info->data_uncompressed_length = (uint16_t)(declared_len - offset);
    }

    while (declared_len - offset >= 3) {
        uint8_t update_header = packet[offset++];
        uint8_t update_code = (uint8_t)(update_header & 0x0Fu);
        uint8_t fragmentation = (uint8_t)((update_header >> 4) & 0x03u);
        uint8_t compression = (uint8_t)((update_header >> 6) & 0x03u);
        uint8_t compression_flags = 0;
        uint16_t size;
        const uint8_t *update_data;

        if ((compression & FASTPATH_OUTPUT_COMPRESSION_USED) != 0u) {
            if (declared_len - offset < 1) {
                return saw_update ? 1 : 0;
            }
            compression_flags = packet[offset++];
        }
        if (declared_len - offset < 2) {
            return saw_update ? 1 : 0;
        }
        size = read_u16_le(packet + offset);
        offset += 2;
        if (size > declared_len - offset) {
            return saw_update ? 1 : 0;
        }

        update_data = packet + offset;
        if (info != NULL) {
            info->kind = XBRDP_SERVER_PDU_UPDATE;
            info->data_pdu_type2 = PDUTYPE2_UPDATE;
            info->data_uncompressed_length = size;
            info->fastpath_update_header = update_header;
            info->fastpath_compression_flags = compression_flags;
        }
        if (update_code == FASTPATH_UPDATETYPE_BITMAP) {
            if ((compression & FASTPATH_OUTPUT_COMPRESSION_USED) != 0u ||
                (fragmentation != FASTPATH_FRAGMENT_SINGLE &&
                 fragmentation != FASTPATH_FRAGMENT_FIRST &&
                 fragmentation != FASTPATH_FRAGMENT_NEXT &&
                 fragmentation != FASTPATH_FRAGMENT_LAST)) {
                if (info != NULL) {
                    ++info->bitmap_compressed_count;
                }
            } else if (fragmentation == FASTPATH_FRAGMENT_SINGLE) {
                saw_update = true;
                (void)parse_bitmap_update_data(update_data,
                                               size,
                                               framebuffer,
                                               framebuffer_width,
                                               framebuffer_height,
                                               info);
            } else {
                if (fragmentation == FASTPATH_FRAGMENT_FIRST) {
                    fastpath_fragment_len = 0;
                    fastpath_fragment_code = update_code;
                }

                if (fastpath_fragment_code == update_code &&
                    size <= FASTPATH_FRAGMENT_MAX - fastpath_fragment_len) {
                    memcpy(fastpath_fragment + fastpath_fragment_len, update_data, size);
                    fastpath_fragment_len += size;

                    if (fragmentation == FASTPATH_FRAGMENT_LAST) {
                        saw_update = true;
                        (void)parse_bitmap_update_data(fastpath_fragment,
                                                       fastpath_fragment_len,
                                                       framebuffer,
                                                       framebuffer_width,
                                                       framebuffer_height,
                                                       info);
                        fastpath_fragment_len = 0;
                    }
                } else {
                    fastpath_fragment_len = 0;
                }
            }
        } else if (update_code == FASTPATH_UPDATETYPE_PTR_NULL ||
                   update_code == FASTPATH_UPDATETYPE_PTR_DEFAULT ||
                   update_code == FASTPATH_UPDATETYPE_PTR_POSITION ||
                   update_code == FASTPATH_UPDATETYPE_COLOR ||
                   update_code == FASTPATH_UPDATETYPE_CACHED ||
                   update_code == FASTPATH_UPDATETYPE_POINTER) {
            if ((compression & FASTPATH_OUTPUT_COMPRESSION_USED) == 0u &&
                fragmentation == FASTPATH_FRAGMENT_SINGLE &&
                parse_pointer_update_data(update_data, size, update_code, info)) {
                saw_update = true;
            }
        }
        offset += size;
    }

    return 1;
}

static void parse_save_session_info(const uint8_t *data,
                                    int length,
                                    int offset,
                                    XbRdpServerPduInfo *info)
{
    int pos;
    uint32_t field_len;

    if (info == NULL || length - offset < 22) {
        return;
    }

    info->save_session_info_type = read_u32_le(data + offset + 18);
    if (info->save_session_info_type != 3u || length - offset < 28) {
        return;
    }

    pos = offset + 22;
    info->save_session_extended_length = read_u16_le(data + pos);
    info->save_session_fields_present = read_u32_le(data + pos + 2);
    pos += 6;

    if ((info->save_session_fields_present & LOGON_EX_AUTORECONNECTCOOKIE) != 0u) {
        if (length - pos < 4) {
            return;
        }
        field_len = read_u32_le(data + pos);
        pos += 4;
        if (field_len > (uint32_t)(length - pos)) {
            return;
        }
        pos += (int)field_len;
    }

    if ((info->save_session_fields_present & LOGON_EX_LOGONERRORS) != 0u) {
        if (length - pos < 12) {
            return;
        }
        field_len = read_u32_le(data + pos);
        pos += 4;
        if (field_len < 8 || field_len > (uint32_t)(length - pos)) {
            return;
        }
        info->save_session_logon_error_type = read_u32_le(data + pos);
        info->save_session_logon_error_data = read_u32_le(data + pos + 4);
    }
}

static XbRdpServerPduKind classify_share_control(const uint8_t *data,
                                                 int length,
                                                 int offset,
                                                 uint16_t security_flags,
                                                 XbRdpServerPduInfo *info)
{
    uint16_t total_length;
    uint16_t pdu_type;
    uint16_t pdu_type_kind;

    if (length - offset < 6) {
        return XBRDP_SERVER_PDU_UNKNOWN;
    }

    total_length = read_u16_le(data + offset);
    if (total_length < 6 || total_length > length - offset) {
        return XBRDP_SERVER_PDU_UNKNOWN;
    }

    pdu_type = read_u16_le(data + offset + 2);
    pdu_type_kind = (uint16_t)(pdu_type & 0x0Fu);
    if (info != NULL) {
        info->security_flags = security_flags;
        info->share_total_length = total_length;
        info->share_pdu_type = pdu_type;
        info->share_source = read_u16_le(data + offset + 4);
        if (total_length >= 10 && length - offset >= 10) {
            info->share_id = read_u32_le(data + offset + 6);
        }
    }

    if (pdu_type_kind == PDUTYPE_DEMANDACTIVEPDU) {
        return XBRDP_SERVER_PDU_DEMAND_ACTIVE;
    }
    if (pdu_type_kind == PDUTYPE_DEACTIVATEALLPDU) {
        return XBRDP_SERVER_PDU_DEACTIVATE_ALL;
    }
    if (pdu_type_kind == PDUTYPE_DATAPDU) {
        if (info != NULL && length - offset >= 18) {
            info->data_uncompressed_length = read_u16_le(data + offset + 12);
            info->data_pdu_type2 = data[offset + 14];
        }
        if (length - offset >= 18) {
            switch (data[offset + 14]) {
                case PDUTYPE2_SYNCHRONIZE:
                    return XBRDP_SERVER_PDU_SYNCHRONIZE;
                case PDUTYPE2_CONTROL:
                    return XBRDP_SERVER_PDU_CONTROL;
                case PDUTYPE2_FONTMAP:
                    return XBRDP_SERVER_PDU_FONT_MAP;
                case PDUTYPE2_UPDATE:
                    return XBRDP_SERVER_PDU_UPDATE;
                case PDUTYPE2_SAVE_SESSION_INFO:
                    parse_save_session_info(data, length, offset, info);
                    return XBRDP_SERVER_PDU_SAVE_SESSION_INFO;
                default:
                    break;
            }
        }
        return XBRDP_SERVER_PDU_DATA;
    }

    return XBRDP_SERVER_PDU_UNKNOWN;
}

static XbRdpServerPduKind classify_user_data(const uint8_t *data,
                                             int length,
                                             XbRdpServerPduInfo *info)
{
    uint16_t security_flags = 0;
    XbRdpServerPduKind kind;

    kind = classify_share_control(data, length, 0, 0, info);
    if (kind != XBRDP_SERVER_PDU_UNKNOWN) {
        return kind;
    }

    if (length >= 4) {
        security_flags = read_u16_le(data);
        if ((security_flags & SEC_LICENSE_PKT) != 0) {
            if (info != NULL) {
                info->security_flags = security_flags;
                if (length >= 20) {
                    info->license_message_type = data[4];
                    info->license_error_code = read_u32_le(data + 8);
                    info->license_state_transition = read_u32_le(data + 12);
                }
            }
            return XBRDP_SERVER_PDU_LICENSE;
        }
        if ((security_flags & SEC_INFO_PKT) != 0) {
            return classify_share_control(data, length, 4, security_flags, info);
        }
    }

    return XBRDP_SERVER_PDU_UNKNOWN;
}

XbRdpServerPduKind XbRdp_ClassifyServerPdu(const uint8_t *packet,
                                           int packet_len,
                                           XbRdpServerPduInfo *info)
{
    int offset;
    uint8_t opcode;
    int user_data_length;

    XbRdpServerPduInfo_Init(info);
    if (!parse_tpkt_x224(packet, packet_len, &offset)) {
        return XBRDP_SERVER_PDU_UNKNOWN;
    }

    opcode = packet[offset++];
    if (info != NULL) {
        info->mcs_opcode = (uint8_t)(opcode >> 2);
    }

    if ((opcode >> 2) == MCS_DPUM) {
        if (info != NULL) {
            info->kind = XBRDP_SERVER_PDU_MCS_DISCONNECT;
        }
        return XBRDP_SERVER_PDU_MCS_DISCONNECT;
    }

    if ((opcode >> 2) != MCS_SDIN || packet_len - offset < 6) {
        return XBRDP_SERVER_PDU_UNKNOWN;
    }

    offset += 2;
    if (info != NULL) {
        info->channel_id = read_u16_be(packet + offset);
    }
    offset += 2;
    offset += 1;
    user_data_length = parse_per_length(packet, packet_len, &offset);
    if (user_data_length < 0 || user_data_length > packet_len - offset) {
        return XBRDP_SERVER_PDU_UNKNOWN;
    }

    if (info != NULL) {
        info->user_data_offset = offset;
        info->user_data_length = user_data_length;
    }
    XbRdpServerPduKind kind = classify_user_data(packet + offset, user_data_length, info);
    if (info != NULL) {
        info->kind = kind;
    }
    return kind;
}

int XbRdp_ServerPduIsValidClientLicense(const XbRdpServerPduInfo *info)
{
    return info != NULL &&
           info->kind == XBRDP_SERVER_PDU_LICENSE &&
           info->license_message_type == LICENSE_ERROR_ALERT &&
           info->license_error_code == LICENSE_STATUS_VALID_CLIENT &&
           info->license_state_transition == LICENSE_STATE_NO_TRANSITION;
}

const char *XbRdpServerPduKind_Name(XbRdpServerPduKind kind)
{
    switch (kind) {
        case XBRDP_SERVER_PDU_LICENSE:
            return "license";
        case XBRDP_SERVER_PDU_DEMAND_ACTIVE:
            return "demand active";
        case XBRDP_SERVER_PDU_DEACTIVATE_ALL:
            return "deactivate all";
        case XBRDP_SERVER_PDU_DATA:
            return "data";
        case XBRDP_SERVER_PDU_SYNCHRONIZE:
            return "synchronize";
        case XBRDP_SERVER_PDU_CONTROL:
            return "control";
        case XBRDP_SERVER_PDU_FONT_MAP:
            return "font map";
        case XBRDP_SERVER_PDU_UPDATE:
            return "update";
        case XBRDP_SERVER_PDU_SAVE_SESSION_INFO:
            return "save session";
        case XBRDP_SERVER_PDU_MCS_DISCONNECT:
            return "MCS disconnect";
        case XBRDP_SERVER_PDU_UNKNOWN:
        default:
            return "unknown";
    }
}
