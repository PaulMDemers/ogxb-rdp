#ifndef XBRDP_PDU_H
#define XBRDP_PDU_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum XbRdpServerPduKind {
    XBRDP_SERVER_PDU_UNKNOWN = 0,
    XBRDP_SERVER_PDU_LICENSE,
    XBRDP_SERVER_PDU_DEMAND_ACTIVE,
    XBRDP_SERVER_PDU_DEACTIVATE_ALL,
    XBRDP_SERVER_PDU_DATA,
    XBRDP_SERVER_PDU_SYNCHRONIZE,
    XBRDP_SERVER_PDU_CONTROL,
    XBRDP_SERVER_PDU_FONT_MAP,
    XBRDP_SERVER_PDU_UPDATE,
    XBRDP_SERVER_PDU_SAVE_SESSION_INFO,
    XBRDP_SERVER_PDU_MCS_DISCONNECT
} XbRdpServerPduKind;

enum {
    XBRDP_POINTER_MAX_WIDTH = 96,
    XBRDP_POINTER_MAX_HEIGHT = 96,
    XBRDP_POINTER_MAX_PIXELS = XBRDP_POINTER_MAX_WIDTH * XBRDP_POINTER_MAX_HEIGHT,
    XBRDP_POINTER_CACHE_SIZE = 16
};

typedef struct XbRdpPointerImage {
    uint8_t valid;
    uint8_t visible;
    uint16_t cache_index;
    uint16_t width;
    uint16_t height;
    uint16_t hot_x;
    uint16_t hot_y;
    uint32_t pixels[XBRDP_POINTER_MAX_PIXELS];
} XbRdpPointerImage;

typedef struct XbRdpServerPduInfo {
    XbRdpServerPduKind kind;
    uint8_t mcs_opcode;
    uint16_t channel_id;
    uint16_t security_flags;
    uint32_t share_id;
    uint16_t share_source;
    uint16_t share_total_length;
    uint16_t share_pdu_type;
    uint16_t data_uncompressed_length;
    uint8_t data_pdu_type2;
    uint8_t license_message_type;
    uint32_t license_error_code;
    uint32_t license_state_transition;
    uint16_t update_type;
    uint16_t bitmap_rect_count;
    uint16_t bitmap_uncompressed_count;
    uint16_t bitmap_compressed_count;
    uint16_t bitmap_first_bpp;
    uint16_t bitmap_first_left;
    uint16_t bitmap_first_top;
    uint16_t bitmap_first_width;
    uint16_t bitmap_first_height;
    uint8_t bitmap_has_dirty_rect;
    uint16_t bitmap_dirty_left;
    uint16_t bitmap_dirty_top;
    uint16_t bitmap_dirty_right;
    uint16_t bitmap_dirty_bottom;
    uint16_t bitmap_decode_ms;
    uint16_t pointer_update_type;
    uint16_t pointer_x;
    uint16_t pointer_y;
    uint16_t pointer_cache_index;
    uint16_t pointer_width;
    uint16_t pointer_height;
    uint16_t pointer_hot_x;
    uint16_t pointer_hot_y;
    uint32_t pointer_system_type;
    uint8_t pointer_visible;
    uint8_t pointer_has_image;
    uint8_t fastpath_update_header;
    uint8_t fastpath_compression_flags;
    uint32_t save_session_info_type;
    uint16_t save_session_extended_length;
    uint32_t save_session_fields_present;
    uint32_t save_session_logon_error_type;
    uint32_t save_session_logon_error_data;
    int user_data_offset;
    int user_data_length;
} XbRdpServerPduInfo;

void XbRdpServerPduInfo_Init(XbRdpServerPduInfo *info);
int XbRdp_BuildClientInfoPdu(uint8_t *dst,
                             int dst_size,
                             uint16_t initiator,
                             uint16_t channel_id,
                             const char *domain,
                             const char *username,
                             const char *password);
int XbRdp_BuildConfirmActivePdu(uint8_t *dst,
                                int dst_size,
                                uint16_t initiator,
                                uint16_t channel_id,
                                uint32_t share_id,
                                uint16_t width,
                                uint16_t height,
                                uint16_t depth);
int XbRdp_BuildSynchronizePdu(uint8_t *dst,
                              int dst_size,
                              uint16_t initiator,
                              uint16_t channel_id,
                              uint32_t share_id);
int XbRdp_BuildControlPdu(uint8_t *dst,
                          int dst_size,
                          uint16_t initiator,
                          uint16_t channel_id,
                          uint32_t share_id,
                          uint16_t action);
int XbRdp_BuildFontListPdu(uint8_t *dst,
                           int dst_size,
                           uint16_t initiator,
                           uint16_t channel_id,
                           uint32_t share_id,
                           uint16_t sequence);
int XbRdp_BuildPersistentKeyListPdu(uint8_t *dst,
                                    int dst_size,
                                    uint16_t initiator,
                                    uint16_t channel_id,
                                    uint32_t share_id);
int XbRdp_BuildInputSynchronizePdu(uint8_t *dst,
                                   int dst_size,
                                   uint16_t initiator,
                                   uint16_t channel_id,
                                   uint32_t share_id,
                                   uint16_t toggle_flags);
int XbRdp_BuildPointerEventPdu(uint8_t *dst,
                               int dst_size,
                               uint16_t initiator,
                               uint16_t channel_id,
                               uint32_t share_id,
                               uint16_t pointer_flags,
                               uint16_t x,
                               uint16_t y);
int XbRdp_BuildKeyboardEventPdu(uint8_t *dst,
                                int dst_size,
                                uint16_t initiator,
                                uint16_t channel_id,
                                uint32_t share_id,
                                uint16_t keyboard_flags,
                                uint16_t key_code);
int XbRdp_BuildClientWindowStatusPdu(uint8_t *dst,
                                     int dst_size,
                                     uint16_t initiator,
                                     uint16_t channel_id,
                                     uint32_t share_id,
                                     uint16_t width,
                                     uint16_t height);
int XbRdp_BuildSuppressOutputPdu(uint8_t *dst,
                                 int dst_size,
                                 uint16_t initiator,
                                 uint16_t channel_id,
                                 uint32_t share_id);
int XbRdp_BuildRefreshRectPdu(uint8_t *dst,
                              int dst_size,
                              uint16_t initiator,
                              uint16_t channel_id,
                              uint32_t share_id,
                              uint16_t width,
                              uint16_t height);
int XbRdp_ApplyBitmapUpdatePdu(const uint8_t *packet,
                               int packet_len,
                               uint32_t *framebuffer,
                               int framebuffer_width,
                               int framebuffer_height,
                               XbRdpServerPduInfo *info);
int XbRdp_ApplyFastPathOutputPdu(const uint8_t *packet,
                                 int packet_len,
                                 uint32_t *framebuffer,
                                 int framebuffer_width,
                                 int framebuffer_height,
                                 XbRdpServerPduInfo *info);
int XbRdp_TakeDecodedPointerImage(XbRdpPointerImage *image);
XbRdpServerPduKind XbRdp_ClassifyServerPdu(const uint8_t *packet,
                                           int packet_len,
                                           XbRdpServerPduInfo *info);
int XbRdp_ServerPduIsValidClientLicense(const XbRdpServerPduInfo *info);
const char *XbRdpServerPduKind_Name(XbRdpServerPduKind kind);

#ifdef __cplusplus
}
#endif

#endif
