#ifndef XBRDP_USB_INPUT_H
#define XBRDP_USB_INPUT_H

#include <stdbool.h>
#include <stdint.h>
#include <usbh_hid.h>
#include <xid_driver.h>

#include "rdp_tls.h"

enum {
    XBRDP_HID_MAX_DEVICES = 8,
    XBRDP_HID_REPORT_MAX = 16,
    XBRDP_USB_TEXT_MAX = 32,
    XBRDP_XID_MAX_CONTROLLERS = 4,
    XBRDP_XID_REPORT_MAX = 32
};

typedef enum XbRdpUsbHidKind {
    XBRDP_USB_HID_NONE = 0,
    XBRDP_USB_HID_KEYBOARD,
    XBRDP_USB_HID_MOUSE
} XbRdpUsbHidKind;

typedef struct XbRdpUsbInputSlot {
    HID_DEV_T *hdev;
    struct XbRdpUsbInputState *owner;
    uint32_t uid;
    XbRdpUsbHidKind kind;
    bool active;
    bool read_started;
    volatile bool report_ready;
    volatile uint8_t report_len;
    uint8_t report[XBRDP_HID_REPORT_MAX];
    uint8_t previous_keyboard[8];
    uint8_t previous_buttons;
} XbRdpUsbInputSlot;

typedef struct XbRdpXidInputSlot {
    xid_dev_t *xid;
    struct XbRdpUsbInputState *owner;
    uint32_t uid;
    bool active;
    bool read_started;
    volatile bool report_ready;
    volatile uint8_t report_len;
    uint8_t report[XBRDP_XID_REPORT_MAX];
    uint16_t previous_buttons;
} XbRdpXidInputSlot;

typedef struct XbRdpUsbInputState {
    bool initialized;
    XbRdpUsbInputSlot slots[XBRDP_HID_MAX_DEVICES];
    XbRdpXidInputSlot xid_slots[XBRDP_XID_MAX_CONTROLLERS];
    int keyboard_count;
    int mouse_count;
    int controller_count;
    int mouse_speed_percent;
    int mouse_remainder_x;
    int mouse_remainder_y;
    int controller_speed_percent;
    unsigned long report_count;
    unsigned long event_count;
    unsigned long controller_report_count;
    unsigned long controller_event_count;
    bool overlay_toggle_requested;
    bool render_toggle_requested;
    bool video_toggle_requested;
    bool menu_accept_requested;
    bool menu_back_requested;
    int menu_move_delta;
    bool menu_save_requested;
    bool menu_reload_requested;
    bool menu_edit_requested;
    bool menu_new_requested;
    bool menu_delete_requested;
    bool menu_help_requested;
    bool menu_backspace_requested;
    bool menu_tab_requested;
    bool menu_reverse_tab_requested;
    bool menu_home_requested;
    bool menu_end_requested;
    bool menu_mouse_left_requested;
    bool menu_mouse_right_requested;
    int menu_mouse_x;
    int menu_mouse_y;
    char menu_text[XBRDP_USB_TEXT_MAX];
    int menu_text_len;
    int last_error;
} XbRdpUsbInputState;

void XbRdpUsbInput_Init(XbRdpUsbInputState *state);
void XbRdpUsbInput_Poll(XbRdpUsbInputState *state,
                        XbRdpSession *session,
                        XbRdpTlsMcsResult *tls_mcs,
                        int *pointer_x,
                        int *pointer_y,
                        int pointer_width,
                        int pointer_height,
                        unsigned int frame);
int XbRdpUsbInput_KeyboardCount(const XbRdpUsbInputState *state);
int XbRdpUsbInput_MouseCount(const XbRdpUsbInputState *state);
int XbRdpUsbInput_ControllerCount(const XbRdpUsbInputState *state);
int XbRdpUsbInput_MouseSpeedPercent(const XbRdpUsbInputState *state);
int XbRdpUsbInput_ControllerSpeedPercent(const XbRdpUsbInputState *state);
void XbRdpUsbInput_AdjustMouseSpeed(XbRdpUsbInputState *state, int delta_percent);
void XbRdpUsbInput_ResetMouseSpeed(XbRdpUsbInputState *state);
unsigned long XbRdpUsbInput_ReportCount(const XbRdpUsbInputState *state);
unsigned long XbRdpUsbInput_EventCount(const XbRdpUsbInputState *state);
unsigned long XbRdpUsbInput_ControllerReportCount(const XbRdpUsbInputState *state);
unsigned long XbRdpUsbInput_ControllerEventCount(const XbRdpUsbInputState *state);
bool XbRdpUsbInput_TakeOverlayToggle(XbRdpUsbInputState *state);
bool XbRdpUsbInput_TakeRenderToggle(XbRdpUsbInputState *state);
bool XbRdpUsbInput_TakeVideoToggle(XbRdpUsbInputState *state);
bool XbRdpUsbInput_TakeMenuAccept(XbRdpUsbInputState *state);
bool XbRdpUsbInput_TakeMenuBack(XbRdpUsbInputState *state);
int XbRdpUsbInput_TakeMenuMove(XbRdpUsbInputState *state);
bool XbRdpUsbInput_TakeMenuSave(XbRdpUsbInputState *state);
bool XbRdpUsbInput_TakeMenuReload(XbRdpUsbInputState *state);
bool XbRdpUsbInput_TakeMenuEdit(XbRdpUsbInputState *state);
bool XbRdpUsbInput_TakeMenuNew(XbRdpUsbInputState *state);
bool XbRdpUsbInput_TakeMenuDelete(XbRdpUsbInputState *state);
bool XbRdpUsbInput_TakeMenuHelp(XbRdpUsbInputState *state);
bool XbRdpUsbInput_TakeMenuBackspace(XbRdpUsbInputState *state);
bool XbRdpUsbInput_TakeMenuTab(XbRdpUsbInputState *state);
bool XbRdpUsbInput_TakeMenuReverseTab(XbRdpUsbInputState *state);
bool XbRdpUsbInput_TakeMenuHome(XbRdpUsbInputState *state);
bool XbRdpUsbInput_TakeMenuEnd(XbRdpUsbInputState *state);
bool XbRdpUsbInput_TakeMenuMouseLeft(XbRdpUsbInputState *state, int *x, int *y);
bool XbRdpUsbInput_TakeMenuMouseRight(XbRdpUsbInputState *state, int *x, int *y);
int XbRdpUsbInput_TakeMenuText(XbRdpUsbInputState *state, char *dst, int dst_size);
int XbRdpUsbInput_LastError(const XbRdpUsbInputState *state);

#endif
