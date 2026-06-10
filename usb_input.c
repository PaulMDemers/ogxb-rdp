#include "usb_input.h"

#include <string.h>
#include <usbh_hid.h>
#include <usbh_lib.h>
#include <xid_driver.h>

#include "rdp_config.h"
#include "rdp_input.h"

enum {
    XBRDP_HID_BOOT_SUBCLASS = 1,
    XBRDP_HID_BOOT_KEYBOARD = 1,
    XBRDP_HID_BOOT_MOUSE = 2,
    XBRDP_HID_BOOT_PROTOCOL = 0,
    XBRDP_USB_USAGE_F1 = 58,
    XBRDP_USB_USAGE_F5 = 62,
    XBRDP_USB_USAGE_F6 = 63,
    XBRDP_USB_USAGE_F7 = 64,
    XBRDP_USB_USAGE_F8 = 65,
    XBRDP_USB_USAGE_F2 = 59,
    XBRDP_USB_USAGE_F3 = 60,
    XBRDP_USB_USAGE_F9 = 66,
    XBRDP_USB_USAGE_F10 = 67,
    XBRDP_USB_USAGE_F11 = 68,
    XBRDP_USB_USAGE_F12 = 69,
    XBRDP_USB_USAGE_ENTER = 40,
    XBRDP_USB_USAGE_ESCAPE = 41,
    XBRDP_USB_USAGE_BACKSPACE = 42,
    XBRDP_USB_USAGE_TAB = 43,
    XBRDP_USB_USAGE_SPACE = 44,
    XBRDP_USB_USAGE_HOME = 74,
    XBRDP_USB_USAGE_DELETE = 76,
    XBRDP_USB_USAGE_END = 77,
    XBRDP_USB_USAGE_ARROW_DOWN = 81,
    XBRDP_USB_USAGE_ARROW_UP = 82
};

enum {
    XBRDP_USB_MOD_LEFT_CTRL = 0x01,
    XBRDP_USB_MOD_LEFT_SHIFT = 0x02,
    XBRDP_USB_MOD_RIGHT_CTRL = 0x10,
    XBRDP_USB_MOD_RIGHT_SHIFT = 0x20
};

enum {
    XBRDP_XID_BUTTON_DPAD_UP = 0x0001,
    XBRDP_XID_BUTTON_DPAD_DOWN = 0x0002,
    XBRDP_XID_BUTTON_DPAD_LEFT = 0x0004,
    XBRDP_XID_BUTTON_DPAD_RIGHT = 0x0008,
    XBRDP_XID_BUTTON_START = 0x0010,
    XBRDP_XID_BUTTON_BACK = 0x0020,
    XBRDP_XID_BUTTON_A = 0x0100,
    XBRDP_XID_BUTTON_B = 0x0200,
    XBRDP_XID_BUTTON_X = 0x0400,
    XBRDP_XID_BUTTON_Y = 0x0800,
    XBRDP_XID_BUTTON_BLACK = 0x1000,
    XBRDP_XID_BUTTON_WHITE = 0x2000,
    XBRDP_XID_BUTTON_LTRIGGER = 0x4000,
    XBRDP_XID_BUTTON_RTRIGGER = 0x8000
};

enum {
    XBRDP_MOUSE_SPEED_MIN = 25,
    XBRDP_MOUSE_SPEED_MAX = 400,
    XBRDP_MOUSE_SPEED_DEFAULT = 100,
    XBRDP_MOUSE_SPEED_STEP = 25
};

enum {
    XBRDP_XID_BUTTON_DEADZONE = 0x20,
    XBRDP_XID_STICK_DEADZONE = 7500,
    XBRDP_XID_STICK_SCALE = 4096,
    XBRDP_XID_SCROLL_FRAMES = 6,
    XBRDP_XID_SPEED_DEFAULT = 200
};

static int clamp_int(int value, int low, int high)
{
    if (value < low) {
        return low;
    }
    if (value > high) {
        return high;
    }
    return value;
}

static int scale_mouse_delta(int delta, int speed_percent, int *remainder)
{
    int scaled;
    int output;

    if (remainder == 0) {
        return delta;
    }

    scaled = delta * speed_percent + *remainder;
    output = scaled / 100;
    *remainder = scaled % 100;
    return output;
}

static uint16_t read_le16(const uint8_t *src)
{
    return (uint16_t)src[0] | (uint16_t)((uint16_t)src[1] << 8);
}

static int axis_to_delta(int16_t axis, int speed_percent)
{
    int value = axis;
    int sign = 1;
    int magnitude;
    int delta;

    if (value < 0) {
        sign = -1;
        value = -value;
    }
    if (value <= XBRDP_XID_STICK_DEADZONE) {
        return 0;
    }
    magnitude = value - XBRDP_XID_STICK_DEADZONE;
    delta = 1 + magnitude / XBRDP_XID_STICK_SCALE;
    if (delta > 8) {
        delta = 8;
    }
    return (delta * speed_percent / 100) * sign;
}

static void cycle_controller_speed(XbRdpUsbInputState *state)
{
    if (state == 0) {
        return;
    }

    if (state->controller_speed_percent < 400) {
        state->controller_speed_percent = 400;
    } else if (state->controller_speed_percent < 800) {
        state->controller_speed_percent = 800;
    } else {
        state->controller_speed_percent = 200;
    }
}

static void hid_disconnect_callback(HID_DEV_T *hdev, int param)
{
    (void)param;

    if (hdev == 0 || hdev->user_data == 0) {
        return;
    }

    XbRdpUsbInputSlot *slot = (XbRdpUsbInputSlot *)hdev->user_data;
    memset(slot, 0, sizeof(*slot));
    hdev->user_data = 0;
}

static XbRdpUsbInputSlot *find_slot_for_hdev(XbRdpUsbInputState *state, HID_DEV_T *hdev)
{
    if (state == 0 || hdev == 0) {
        return 0;
    }

    for (int i = 0; i < XBRDP_HID_MAX_DEVICES; ++i) {
        if (state->slots[i].active && state->slots[i].hdev == hdev) {
            return &state->slots[i];
        }
    }
    return 0;
}

static XbRdpUsbInputSlot *alloc_slot(XbRdpUsbInputState *state)
{
    if (state == 0) {
        return 0;
    }

    for (int i = 0; i < XBRDP_HID_MAX_DEVICES; ++i) {
        if (!state->slots[i].active) {
            memset(&state->slots[i], 0, sizeof(state->slots[i]));
            state->slots[i].owner = state;
            return &state->slots[i];
        }
    }
    return 0;
}

static XbRdpXidInputSlot *find_xid_slot(XbRdpUsbInputState *state, xid_dev_t *xid)
{
    if (state == 0 || xid == 0) {
        return 0;
    }

    for (int i = 0; i < XBRDP_XID_MAX_CONTROLLERS; ++i) {
        if (state->xid_slots[i].active && state->xid_slots[i].xid == xid) {
            return &state->xid_slots[i];
        }
    }
    return 0;
}

static XbRdpXidInputSlot *alloc_xid_slot(XbRdpUsbInputState *state)
{
    if (state == 0) {
        return 0;
    }

    for (int i = 0; i < XBRDP_XID_MAX_CONTROLLERS; ++i) {
        if (!state->xid_slots[i].active) {
            memset(&state->xid_slots[i], 0, sizeof(state->xid_slots[i]));
            state->xid_slots[i].owner = state;
            return &state->xid_slots[i];
        }
    }
    return 0;
}

static void hid_read_callback(HID_DEV_T *hdev,
                              uint16_t ep_addr,
                              int status,
                              uint8_t *rdata,
                              uint32_t data_len)
{
    (void)ep_addr;

    if (hdev == 0 || hdev->user_data == 0) {
        return;
    }

    XbRdpUsbInputSlot *slot = (XbRdpUsbInputSlot *)hdev->user_data;
    XbRdpUsbInputState *state = slot->owner;

    if (state != 0 && status < 0) {
        state->last_error = status;
        return;
    }

    if (rdata == 0 || data_len == 0) {
        return;
    }

    if (data_len > XBRDP_HID_REPORT_MAX) {
        data_len = XBRDP_HID_REPORT_MAX;
    }

    memcpy(slot->report, rdata, data_len);
    slot->report_len = (uint8_t)data_len;
    slot->report_ready = true;

    if (state != 0) {
        ++state->report_count;
    }
}

static void xid_read_callback(UTR_T *utr)
{
    xid_dev_t *xid;
    XbRdpXidInputSlot *slot;
    uint32_t data_len;

    if (utr == 0) {
        return;
    }

    xid = (xid_dev_t *)utr->context;
    if (xid == 0 || xid->user_data == 0) {
        return;
    }

    slot = (XbRdpXidInputSlot *)xid->user_data;
    if (utr->status < 0) {
        if (slot->owner != 0) {
            slot->owner->last_error = utr->status;
        }
        return;
    }

    data_len = utr->xfer_len;
    if (data_len > XBRDP_XID_REPORT_MAX) {
        data_len = XBRDP_XID_REPORT_MAX;
    }
    if (data_len > 0 && utr->buff != 0) {
        memcpy(slot->report, utr->buff, data_len);
        slot->report_len = (uint8_t)data_len;
        slot->report_ready = true;
        if (slot->owner != 0) {
            ++slot->owner->controller_report_count;
        }
    }

    utr->xfer_len = 0;
    utr->bIsTransferDone = 0;
    usbh_int_xfer(utr);
}

static bool key_in_report(const uint8_t *report, uint8_t usage)
{
    for (int i = 2; i < 8; ++i) {
        if (report[i] == usage) {
            return true;
        }
    }
    return false;
}

static void queue_menu_text(XbRdpUsbInputState *state, char ch)
{
    if (state == 0 || ch == '\0') {
        return;
    }
    if (state->menu_text_len >= XBRDP_USB_TEXT_MAX - 1) {
        return;
    }
    state->menu_text[state->menu_text_len++] = ch;
    state->menu_text[state->menu_text_len] = '\0';
}

static char usage_to_ascii(uint16_t usage, uint8_t modifiers)
{
    bool shift = (modifiers & (XBRDP_USB_MOD_LEFT_SHIFT |
                               XBRDP_USB_MOD_RIGHT_SHIFT)) != 0;

    if (usage >= 4 && usage <= 29) {
        char ch = (char)('a' + (usage - 4));
        return shift ? (char)(ch - 'a' + 'A') : ch;
    }

    if (usage >= 30 && usage <= 38) {
        static const char normal[] = "123456789";
        static const char shifted[] = "!@#$%^&*(";
        return shift ? shifted[usage - 30] : normal[usage - 30];
    }
    if (usage == 39) {
        return shift ? ')' : '0';
    }

    switch (usage) {
        case XBRDP_USB_USAGE_SPACE:
            return ' ';
        case 45:
            return shift ? '_' : '-';
        case 46:
            return shift ? '+' : '=';
        case 47:
            return shift ? '{' : '[';
        case 48:
            return shift ? '}' : ']';
        case 49:
            return shift ? '|' : '\\';
        case 51:
            return shift ? ':' : ';';
        case 52:
            return shift ? '"' : '\'';
        case 53:
            return shift ? '~' : '`';
        case 54:
            return shift ? '<' : ',';
        case 55:
            return shift ? '>' : '.';
        case 56:
            return shift ? '?' : '/';
        default:
            return '\0';
    }
}

static void send_keyboard_usage(XbRdpSession *session,
                                XbRdpTlsMcsResult *tls_mcs,
                                XbRdpUsbInputState *state,
                                uint16_t usage,
                                uint8_t modifiers,
                                bool down)
{
    uint16_t key_code = 0;
    uint16_t flags = down ? XBRDP_KEYBOARD_FLAG_DOWN : XBRDP_KEYBOARD_FLAG_RELEASE;
    bool extended = false;

    if (usage == XBRDP_USB_USAGE_F7 ||
        usage == XBRDP_USB_USAGE_F8 ||
        (usage >= XBRDP_USB_USAGE_F9 && usage <= XBRDP_USB_USAGE_F12)) {
        if (state != 0 && down) {
            if (usage == XBRDP_USB_USAGE_F7) {
                state->video_toggle_requested = true;
            } else if (usage == XBRDP_USB_USAGE_F8) {
                state->render_toggle_requested = true;
            } else if (usage == XBRDP_USB_USAGE_F9) {
                XbRdpUsbInput_AdjustMouseSpeed(state, -XBRDP_MOUSE_SPEED_STEP);
            } else if (usage == XBRDP_USB_USAGE_F10) {
                XbRdpUsbInput_AdjustMouseSpeed(state, XBRDP_MOUSE_SPEED_STEP);
            } else if (usage == XBRDP_USB_USAGE_F11) {
                XbRdpUsbInput_ResetMouseSpeed(state);
            } else {
                state->overlay_toggle_requested = true;
            }
        }
        return;
    }

    if (session == 0) {
        if (state != 0 && down) {
            char text = usage_to_ascii(usage, modifiers);
            queue_menu_text(state, text);
            if (usage == XBRDP_USB_USAGE_ENTER || usage == XBRDP_USB_USAGE_SPACE) {
                state->menu_accept_requested = true;
            } else if (usage == XBRDP_USB_USAGE_ESCAPE) {
                state->menu_back_requested = true;
            } else if (usage == XBRDP_USB_USAGE_BACKSPACE) {
                state->menu_backspace_requested = true;
            } else if (usage == XBRDP_USB_USAGE_TAB) {
                if ((modifiers & (XBRDP_USB_MOD_LEFT_SHIFT |
                                  XBRDP_USB_MOD_RIGHT_SHIFT)) != 0) {
                    state->menu_reverse_tab_requested = true;
                } else {
                    state->menu_tab_requested = true;
                }
            } else if (usage == XBRDP_USB_USAGE_ARROW_UP) {
                --state->menu_move_delta;
            } else if (usage == XBRDP_USB_USAGE_ARROW_DOWN) {
                ++state->menu_move_delta;
            } else if (usage == XBRDP_USB_USAGE_HOME) {
                state->menu_home_requested = true;
            } else if (usage == XBRDP_USB_USAGE_END) {
                state->menu_end_requested = true;
            } else if (usage == XBRDP_USB_USAGE_F1) {
                state->menu_help_requested = true;
            } else if (usage == XBRDP_USB_USAGE_F2) {
                state->menu_edit_requested = true;
            } else if (usage == XBRDP_USB_USAGE_F3) {
                state->menu_new_requested = true;
            } else if (usage == XBRDP_USB_USAGE_F5) {
                state->menu_save_requested = true;
            } else if (usage == XBRDP_USB_USAGE_F6) {
                state->menu_reload_requested = true;
            } else if (usage == XBRDP_USB_USAGE_DELETE) {
                state->menu_delete_requested = true;
            }
        }
        return;
    }

    if (!XbRdp_MapUsbKeyUsage(usage, &key_code, &extended)) {
        return;
    }
    if (extended) {
        flags |= XBRDP_KEYBOARD_FLAG_EXTENDED;
    }
    XbRdp_SessionSendKeyboardEvent(session, flags, key_code, tls_mcs);
    if (state != 0) {
        ++state->event_count;
    }
}

static void process_keyboard_report(XbRdpUsbInputSlot *slot,
                                    XbRdpSession *session,
                                    XbRdpTlsMcsResult *tls_mcs)
{
    uint8_t report[8];

    if (slot->report_len < sizeof(report)) {
        return;
    }
    memcpy(report, slot->report, sizeof(report));

    for (int bit = 0; bit < 8; ++bit) {
        uint8_t mask = (uint8_t)(1u << bit);
        bool was_down = (slot->previous_keyboard[0] & mask) != 0;
        bool is_down = (report[0] & mask) != 0;

        if (was_down != is_down) {
            send_keyboard_usage(session,
                                tls_mcs,
                                slot->owner,
                                (uint16_t)(224 + bit),
                                report[0],
                                is_down);
        }
    }

    for (int i = 2; i < 8; ++i) {
        uint8_t usage = report[i];
        if (usage >= 4 && !key_in_report(slot->previous_keyboard, usage)) {
            send_keyboard_usage(session, tls_mcs, slot->owner, usage, report[0], true);
        }
    }

    for (int i = 2; i < 8; ++i) {
        uint8_t usage = slot->previous_keyboard[i];
        if (usage >= 4 && !key_in_report(report, usage)) {
            send_keyboard_usage(session,
                                tls_mcs,
                                slot->owner,
                                usage,
                                slot->previous_keyboard[0],
                                false);
        }
    }

    memcpy(slot->previous_keyboard, report, sizeof(slot->previous_keyboard));
}

static uint16_t mouse_button_flag(int bit)
{
    switch (bit) {
        case 0:
            return XBRDP_POINTER_FLAG_BUTTON1;
        case 1:
            return XBRDP_POINTER_FLAG_BUTTON2;
        case 2:
            return XBRDP_POINTER_FLAG_BUTTON3;
        default:
            return 0;
    }
}

static void send_pointer_event(XbRdpUsbInputState *state,
                               XbRdpSession *session,
                               XbRdpTlsMcsResult *tls_mcs,
                               uint16_t flags,
                               int pointer_x,
                               int pointer_y)
{
    XbRdp_SessionSendPointerEvent(session,
                                  flags,
                                  (uint16_t)pointer_x,
                                  (uint16_t)pointer_y,
                                  tls_mcs);
    if (state != 0) {
        ++state->event_count;
    }
}

static void process_mouse_report(XbRdpUsbInputSlot *slot,
                                 XbRdpSession *session,
                                 XbRdpTlsMcsResult *tls_mcs,
                                 int *pointer_x,
                                 int *pointer_y,
                                 int pointer_width,
                                 int pointer_height)
{
    uint8_t buttons;
    int dx;
    int dy;

    if (slot->report_len < 3 || pointer_x == 0 || pointer_y == 0) {
        return;
    }

    buttons = slot->report[0];
    dx = scale_mouse_delta((int)(int8_t)slot->report[1],
                           slot->owner != 0 ? slot->owner->mouse_speed_percent
                                            : XBRDP_MOUSE_SPEED_DEFAULT,
                           slot->owner != 0 ? &slot->owner->mouse_remainder_x : 0);
    dy = scale_mouse_delta((int)(int8_t)slot->report[2],
                           slot->owner != 0 ? slot->owner->mouse_speed_percent
                                            : XBRDP_MOUSE_SPEED_DEFAULT,
                           slot->owner != 0 ? &slot->owner->mouse_remainder_y : 0);

    if (dx != 0 || dy != 0) {
        *pointer_x = clamp_int(*pointer_x + dx, 0, pointer_width - 1);
        *pointer_y = clamp_int(*pointer_y + dy, 0, pointer_height - 1);
        if (session != 0) {
            send_pointer_event(slot->owner,
                               session,
                               tls_mcs,
                               XBRDP_POINTER_FLAG_MOVE,
                               *pointer_x,
                               *pointer_y);
        }
    }

    for (int bit = 0; bit < 3; ++bit) {
        uint8_t mask = (uint8_t)(1u << bit);
        if ((buttons & mask) != (slot->previous_buttons & mask)) {
            bool down = (buttons & mask) != 0;
            if (session == 0 && down && slot->owner != 0) {
                slot->owner->menu_mouse_x = *pointer_x;
                slot->owner->menu_mouse_y = *pointer_y;
                if (bit == 0) {
                    slot->owner->menu_mouse_left_requested = true;
                } else if (bit == 1) {
                    slot->owner->menu_mouse_right_requested = true;
                }
            } else if (session != 0) {
                uint16_t flags = mouse_button_flag(bit);
                if (down) {
                    flags |= XBRDP_POINTER_FLAG_DOWN;
                }
                send_pointer_event(slot->owner, session, tls_mcs, flags, *pointer_x, *pointer_y);
            }
        }
    }

    if (session != 0 && slot->report_len >= 4 && slot->report[3] != 0) {
        int wheel = (int)(int8_t)slot->report[3];
        uint16_t rotation = wheel > 0 ? 0x0078u : 0x0188u;
        send_pointer_event(slot->owner,
                           session,
                           tls_mcs,
                           (uint16_t)(XBRDP_POINTER_FLAG_WHEEL | rotation),
                           *pointer_x,
                           *pointer_y);
    }

    slot->previous_buttons = buttons;
}

static uint16_t xid_button_flag(int bit)
{
    switch (bit) {
        case 0:
            return XBRDP_XID_BUTTON_DPAD_UP;
        case 1:
            return XBRDP_XID_BUTTON_DPAD_DOWN;
        case 2:
            return XBRDP_XID_BUTTON_DPAD_LEFT;
        case 3:
            return XBRDP_XID_BUTTON_DPAD_RIGHT;
        case 4:
            return XBRDP_XID_BUTTON_START;
        case 5:
            return XBRDP_XID_BUTTON_BACK;
        default:
            return 0;
    }
}

static uint16_t xid_report_buttons(const uint8_t *report, uint32_t len)
{
    uint16_t raw;
    uint16_t buttons = 0;

    if (report == 0 || len < 20) {
        return 0;
    }

    raw = read_le16(&report[2]);
    for (int bit = 0; bit < 6; ++bit) {
        if ((raw & (uint16_t)(1u << bit)) != 0) {
            buttons |= xid_button_flag(bit);
        }
    }

    if (report[4] > XBRDP_XID_BUTTON_DEADZONE) {
        buttons |= XBRDP_XID_BUTTON_A;
    }
    if (report[5] > XBRDP_XID_BUTTON_DEADZONE) {
        buttons |= XBRDP_XID_BUTTON_B;
    }
    if (report[6] > XBRDP_XID_BUTTON_DEADZONE) {
        buttons |= XBRDP_XID_BUTTON_X;
    }
    if (report[7] > XBRDP_XID_BUTTON_DEADZONE) {
        buttons |= XBRDP_XID_BUTTON_Y;
    }
    if (report[8] > XBRDP_XID_BUTTON_DEADZONE) {
        buttons |= XBRDP_XID_BUTTON_BLACK;
    }
    if (report[9] > XBRDP_XID_BUTTON_DEADZONE) {
        buttons |= XBRDP_XID_BUTTON_WHITE;
    }
    if (report[10] > XBRDP_XID_BUTTON_DEADZONE) {
        buttons |= XBRDP_XID_BUTTON_LTRIGGER;
    }
    if (report[11] > XBRDP_XID_BUTTON_DEADZONE) {
        buttons |= XBRDP_XID_BUTTON_RTRIGGER;
    }
    return buttons;
}

static void send_controller_button(XbRdpUsbInputState *state,
                                   XbRdpSession *session,
                                   XbRdpTlsMcsResult *tls_mcs,
                                   uint16_t flags,
                                   int pointer_x,
                                   int pointer_y)
{
    if (session == 0) {
        return;
    }
    send_pointer_event(state, session, tls_mcs, flags, pointer_x, pointer_y);
    if (state != 0) {
        ++state->controller_event_count;
    }
}

static void process_xid_report(XbRdpXidInputSlot *slot,
                               XbRdpSession *session,
                               XbRdpTlsMcsResult *tls_mcs,
                               int *pointer_x,
                               int *pointer_y,
                               int pointer_width,
                               int pointer_height,
                               unsigned int frame)
{
    uint8_t report[XBRDP_XID_REPORT_MAX];
    uint16_t buttons;
    uint16_t changed;
    int16_t stick_x;
    int16_t stick_y;
    int dx;
    int dy;

    if (slot == 0 || slot->report_len < 20 || pointer_x == 0 || pointer_y == 0) {
        return;
    }

    memcpy(report, slot->report, slot->report_len);
    buttons = xid_report_buttons(report, slot->report_len);
    changed = (uint16_t)(buttons ^ slot->previous_buttons);

    if ((changed & XBRDP_XID_BUTTON_BACK) != 0 &&
        (buttons & XBRDP_XID_BUTTON_BACK) != 0 &&
        slot->owner != 0) {
        slot->owner->overlay_toggle_requested = true;
    }
    if ((changed & XBRDP_XID_BUTTON_Y) != 0 &&
        (buttons & XBRDP_XID_BUTTON_Y) != 0) {
        cycle_controller_speed(slot->owner);
    }

    if (session == 0 && slot->owner != 0) {
        if ((changed & (XBRDP_XID_BUTTON_A | XBRDP_XID_BUTTON_START)) != 0 &&
            (buttons & (XBRDP_XID_BUTTON_A | XBRDP_XID_BUTTON_START)) != 0) {
            slot->owner->menu_accept_requested = true;
        }
        if ((changed & XBRDP_XID_BUTTON_B) != 0 &&
            (buttons & XBRDP_XID_BUTTON_B) != 0) {
            slot->owner->menu_back_requested = true;
        }
        if ((changed & XBRDP_XID_BUTTON_DPAD_UP) != 0 &&
            (buttons & XBRDP_XID_BUTTON_DPAD_UP) != 0) {
            --slot->owner->menu_move_delta;
        }
        if ((changed & XBRDP_XID_BUTTON_DPAD_DOWN) != 0 &&
            (buttons & XBRDP_XID_BUTTON_DPAD_DOWN) != 0) {
            ++slot->owner->menu_move_delta;
        }
        if ((changed & XBRDP_XID_BUTTON_X) != 0 &&
            (buttons & XBRDP_XID_BUTTON_X) != 0) {
            if ((buttons & XBRDP_XID_BUTTON_START) != 0) {
                slot->owner->menu_new_requested = true;
            } else {
                slot->owner->menu_edit_requested = true;
            }
        }
        if ((changed & XBRDP_XID_BUTTON_BLACK) != 0 &&
            (buttons & XBRDP_XID_BUTTON_BLACK) != 0) {
            slot->owner->menu_delete_requested = true;
        }
        if ((changed & XBRDP_XID_BUTTON_WHITE) != 0 &&
            (buttons & XBRDP_XID_BUTTON_WHITE) != 0) {
            slot->owner->menu_help_requested = true;
        }
    }

    if ((changed & XBRDP_XID_BUTTON_A) != 0) {
        uint16_t flags = XBRDP_POINTER_FLAG_BUTTON1;
        if ((buttons & XBRDP_XID_BUTTON_A) != 0) {
            flags |= XBRDP_POINTER_FLAG_DOWN;
        }
        send_controller_button(slot->owner, session, tls_mcs, flags, *pointer_x, *pointer_y);
    }
    if ((changed & XBRDP_XID_BUTTON_B) != 0) {
        uint16_t flags = XBRDP_POINTER_FLAG_BUTTON2;
        if ((buttons & XBRDP_XID_BUTTON_B) != 0) {
            flags |= XBRDP_POINTER_FLAG_DOWN;
        }
        send_controller_button(slot->owner, session, tls_mcs, flags, *pointer_x, *pointer_y);
    }
    if ((changed & XBRDP_XID_BUTTON_X) != 0) {
        uint16_t flags = XBRDP_POINTER_FLAG_BUTTON3;
        if ((buttons & XBRDP_XID_BUTTON_X) != 0) {
            flags |= XBRDP_POINTER_FLAG_DOWN;
        }
        send_controller_button(slot->owner, session, tls_mcs, flags, *pointer_x, *pointer_y);
    }

    if ((buttons & (XBRDP_XID_BUTTON_DPAD_UP |
                    XBRDP_XID_BUTTON_DPAD_DOWN |
                    XBRDP_XID_BUTTON_BLACK |
                    XBRDP_XID_BUTTON_WHITE)) != 0 &&
        (frame % XBRDP_XID_SCROLL_FRAMES) == 0) {
        uint16_t rotation = 0;

        if ((buttons & (XBRDP_XID_BUTTON_DPAD_UP | XBRDP_XID_BUTTON_WHITE)) != 0) {
            rotation = 0x0078u;
        } else if ((buttons & (XBRDP_XID_BUTTON_DPAD_DOWN | XBRDP_XID_BUTTON_BLACK)) != 0) {
            rotation = 0x0188u;
        }
        if (rotation != 0) {
            send_controller_button(slot->owner,
                                   session,
                                   tls_mcs,
                                   (uint16_t)(XBRDP_POINTER_FLAG_WHEEL | rotation),
                                   *pointer_x,
                                   *pointer_y);
        }
    }

    stick_x = (int16_t)read_le16(&report[12]);
    stick_y = (int16_t)read_le16(&report[14]);
    dx = axis_to_delta(stick_x,
                       slot->owner != 0 ? slot->owner->controller_speed_percent
                                        : XBRDP_XID_SPEED_DEFAULT);
    dy = -axis_to_delta(stick_y,
                        slot->owner != 0 ? slot->owner->controller_speed_percent
                                         : XBRDP_XID_SPEED_DEFAULT);
    if (dx != 0 || dy != 0) {
        *pointer_x = clamp_int(*pointer_x + dx, 0, pointer_width - 1);
        *pointer_y = clamp_int(*pointer_y + dy, 0, pointer_height - 1);
        if (session != 0) {
            send_pointer_event(slot->owner,
                               session,
                               tls_mcs,
                               XBRDP_POINTER_FLAG_MOVE,
                               *pointer_x,
                               *pointer_y);
            if (slot->owner != 0) {
                ++slot->owner->controller_event_count;
            }
        }
    }

    slot->previous_buttons = buttons;
}

static void bind_hid_device(XbRdpUsbInputState *state, HID_DEV_T *hdev)
{
    XbRdpUsbInputSlot *slot;
    XbRdpUsbHidKind kind;
    int ret;

    if (state == 0 || hdev == 0 || hdev->bSubClassCode != XBRDP_HID_BOOT_SUBCLASS) {
        return;
    }

    if (hdev->bProtocolCode == XBRDP_HID_BOOT_KEYBOARD) {
        kind = XBRDP_USB_HID_KEYBOARD;
    } else if (hdev->bProtocolCode == XBRDP_HID_BOOT_MOUSE) {
        kind = XBRDP_USB_HID_MOUSE;
    } else {
        return;
    }

    slot = find_slot_for_hdev(state, hdev);
    if (slot == 0) {
        slot = alloc_slot(state);
        if (slot == 0) {
            state->last_error = HID_RET_OUT_OF_MEMORY;
            return;
        }
        slot->hdev = hdev;
        slot->uid = hdev->uid;
        slot->kind = kind;
        slot->active = true;
        hdev->user_data = slot;
    }

    if (!slot->read_started) {
        usbh_hid_set_protocol(hdev, XBRDP_HID_BOOT_PROTOCOL);
        usbh_hid_set_idle(hdev, 0, 0);
        ret = usbh_hid_start_int_read(hdev, 0, hid_read_callback);
        if (ret == 0 || ret == HID_RET_XFER_IS_RUNNING) {
            slot->read_started = true;
        } else {
            state->last_error = ret;
        }
    }
}

static void bind_xid_device(XbRdpUsbInputState *state, xid_dev_t *xid)
{
    XbRdpXidInputSlot *slot;
    int ret;

    if (state == 0 || xid == 0 || xid->xid_desc.bType != XID_TYPE_GAMECONTROLLER) {
        return;
    }

    slot = find_xid_slot(state, xid);
    if (slot == 0) {
        slot = alloc_xid_slot(state);
        if (slot == 0) {
            state->last_error = USBH_ERR_MEMORY_OUT;
            return;
        }
        slot->xid = xid;
        slot->uid = xid->uid;
        slot->active = true;
        xid->user_data = slot;
    }

    if (!slot->read_started) {
        ret = usbh_xid_read(xid, 0, xid_read_callback);
        if (ret == 0 || ret == HID_RET_XFER_IS_RUNNING) {
            slot->read_started = true;
        } else {
            state->last_error = ret;
        }
    }
}

static void refresh_counts(XbRdpUsbInputState *state)
{
    state->keyboard_count = 0;
    state->mouse_count = 0;
    state->controller_count = 0;
    for (int i = 0; i < XBRDP_HID_MAX_DEVICES; ++i) {
        if (!state->slots[i].active) {
            continue;
        }
        if (state->slots[i].kind == XBRDP_USB_HID_KEYBOARD) {
            ++state->keyboard_count;
        } else if (state->slots[i].kind == XBRDP_USB_HID_MOUSE) {
            ++state->mouse_count;
        }
    }
    for (int i = 0; i < XBRDP_XID_MAX_CONTROLLERS; ++i) {
        if (state->xid_slots[i].active) {
            ++state->controller_count;
        }
    }
}

void XbRdpUsbInput_Init(XbRdpUsbInputState *state)
{
    if (state == 0) {
        return;
    }

    memset(state, 0, sizeof(*state));
    state->mouse_speed_percent = XBRDP_MOUSE_SPEED_DEFAULT;
    state->controller_speed_percent = XBRDP_XID_SPEED_DEFAULT;
    usbh_core_init();
    usbh_hid_init();
    usbh_xid_init();
    usbh_install_hid_conn_callback(0, hid_disconnect_callback);

    state->initialized = true;
}

void XbRdpUsbInput_Poll(XbRdpUsbInputState *state,
                        XbRdpSession *session,
                        XbRdpTlsMcsResult *tls_mcs,
                        int *pointer_x,
                        int *pointer_y,
                        int pointer_width,
                        int pointer_height,
                        unsigned int frame)
{
    HID_DEV_T *hdev;
    xid_dev_t *xid;

    if (state == 0 || !state->initialized) {
        return;
    }
    if (pointer_width <= 0) {
        pointer_width = 1;
    }
    if (pointer_height <= 0) {
        pointer_height = 1;
    }

    usbh_pooling_hubs();

    for (hdev = usbh_hid_get_device_list(); hdev != 0; hdev = hdev->next) {
        bind_hid_device(state, hdev);
    }
    for (xid = usbh_xid_get_device_list(); xid != 0; xid = xid->next) {
        bind_xid_device(state, xid);
    }

    refresh_counts(state);

    for (int i = 0; i < XBRDP_HID_MAX_DEVICES; ++i) {
        XbRdpUsbInputSlot *slot = &state->slots[i];
        if (!slot->active || !slot->report_ready) {
            continue;
        }

        slot->report_ready = false;
        if (slot->kind == XBRDP_USB_HID_KEYBOARD) {
            process_keyboard_report(slot, session, tls_mcs);
        } else if (slot->kind == XBRDP_USB_HID_MOUSE) {
            process_mouse_report(slot,
                                 session,
                                 tls_mcs,
                                 pointer_x,
                                 pointer_y,
                                 pointer_width,
                                 pointer_height);
        }
    }

    for (int i = 0; i < XBRDP_XID_MAX_CONTROLLERS; ++i) {
        XbRdpXidInputSlot *slot = &state->xid_slots[i];
        if (!slot->active || !slot->report_ready) {
            continue;
        }

        slot->report_ready = false;
        process_xid_report(slot,
                           session,
                           tls_mcs,
                           pointer_x,
                           pointer_y,
                           pointer_width,
                           pointer_height,
                           frame);
    }
}

int XbRdpUsbInput_KeyboardCount(const XbRdpUsbInputState *state)
{
    return state != 0 ? state->keyboard_count : 0;
}

int XbRdpUsbInput_MouseCount(const XbRdpUsbInputState *state)
{
    return state != 0 ? state->mouse_count : 0;
}

int XbRdpUsbInput_ControllerCount(const XbRdpUsbInputState *state)
{
    return state != 0 ? state->controller_count : 0;
}

int XbRdpUsbInput_MouseSpeedPercent(const XbRdpUsbInputState *state)
{
    return state != 0 ? state->mouse_speed_percent : XBRDP_MOUSE_SPEED_DEFAULT;
}

int XbRdpUsbInput_ControllerSpeedPercent(const XbRdpUsbInputState *state)
{
    return state != 0 ? state->controller_speed_percent : XBRDP_XID_SPEED_DEFAULT;
}

void XbRdpUsbInput_AdjustMouseSpeed(XbRdpUsbInputState *state, int delta_percent)
{
    if (state == 0) {
        return;
    }
    state->mouse_speed_percent = clamp_int(state->mouse_speed_percent + delta_percent,
                                           XBRDP_MOUSE_SPEED_MIN,
                                           XBRDP_MOUSE_SPEED_MAX);
    state->mouse_remainder_x = 0;
    state->mouse_remainder_y = 0;
}

void XbRdpUsbInput_ResetMouseSpeed(XbRdpUsbInputState *state)
{
    if (state == 0) {
        return;
    }
    state->mouse_speed_percent = XBRDP_MOUSE_SPEED_DEFAULT;
    state->mouse_remainder_x = 0;
    state->mouse_remainder_y = 0;
}

unsigned long XbRdpUsbInput_ReportCount(const XbRdpUsbInputState *state)
{
    return state != 0 ? state->report_count : 0;
}

unsigned long XbRdpUsbInput_EventCount(const XbRdpUsbInputState *state)
{
    return state != 0 ? state->event_count : 0;
}

unsigned long XbRdpUsbInput_ControllerReportCount(const XbRdpUsbInputState *state)
{
    return state != 0 ? state->controller_report_count : 0;
}

unsigned long XbRdpUsbInput_ControllerEventCount(const XbRdpUsbInputState *state)
{
    return state != 0 ? state->controller_event_count : 0;
}

bool XbRdpUsbInput_TakeOverlayToggle(XbRdpUsbInputState *state)
{
    bool requested;

    if (state == 0) {
        return false;
    }
    requested = state->overlay_toggle_requested;
    state->overlay_toggle_requested = false;
    return requested;
}

bool XbRdpUsbInput_TakeRenderToggle(XbRdpUsbInputState *state)
{
    bool requested;

    if (state == 0) {
        return false;
    }

    requested = state->render_toggle_requested;
    state->render_toggle_requested = false;
    return requested;
}

bool XbRdpUsbInput_TakeVideoToggle(XbRdpUsbInputState *state)
{
    bool requested;

    if (state == 0) {
        return false;
    }

    requested = state->video_toggle_requested;
    state->video_toggle_requested = false;
    return requested;
}

bool XbRdpUsbInput_TakeMenuAccept(XbRdpUsbInputState *state)
{
    bool requested;

    if (state == 0) {
        return false;
    }
    requested = state->menu_accept_requested;
    state->menu_accept_requested = false;
    return requested;
}

bool XbRdpUsbInput_TakeMenuBack(XbRdpUsbInputState *state)
{
    bool requested;

    if (state == 0) {
        return false;
    }
    requested = state->menu_back_requested;
    state->menu_back_requested = false;
    return requested;
}

int XbRdpUsbInput_TakeMenuMove(XbRdpUsbInputState *state)
{
    int delta;

    if (state == 0) {
        return 0;
    }
    delta = state->menu_move_delta;
    state->menu_move_delta = 0;
    return delta;
}

bool XbRdpUsbInput_TakeMenuSave(XbRdpUsbInputState *state)
{
    bool requested;

    if (state == 0) {
        return false;
    }
    requested = state->menu_save_requested;
    state->menu_save_requested = false;
    return requested;
}

bool XbRdpUsbInput_TakeMenuReload(XbRdpUsbInputState *state)
{
    bool requested;

    if (state == 0) {
        return false;
    }
    requested = state->menu_reload_requested;
    state->menu_reload_requested = false;
    return requested;
}

bool XbRdpUsbInput_TakeMenuEdit(XbRdpUsbInputState *state)
{
    bool requested;

    if (state == 0) {
        return false;
    }
    requested = state->menu_edit_requested;
    state->menu_edit_requested = false;
    return requested;
}

bool XbRdpUsbInput_TakeMenuNew(XbRdpUsbInputState *state)
{
    bool requested;

    if (state == 0) {
        return false;
    }
    requested = state->menu_new_requested;
    state->menu_new_requested = false;
    return requested;
}

bool XbRdpUsbInput_TakeMenuDelete(XbRdpUsbInputState *state)
{
    bool requested;

    if (state == 0) {
        return false;
    }
    requested = state->menu_delete_requested;
    state->menu_delete_requested = false;
    return requested;
}

bool XbRdpUsbInput_TakeMenuHelp(XbRdpUsbInputState *state)
{
    bool requested;

    if (state == 0) {
        return false;
    }
    requested = state->menu_help_requested;
    state->menu_help_requested = false;
    return requested;
}

bool XbRdpUsbInput_TakeMenuBackspace(XbRdpUsbInputState *state)
{
    bool requested;

    if (state == 0) {
        return false;
    }
    requested = state->menu_backspace_requested;
    state->menu_backspace_requested = false;
    return requested;
}

bool XbRdpUsbInput_TakeMenuTab(XbRdpUsbInputState *state)
{
    bool requested;

    if (state == 0) {
        return false;
    }
    requested = state->menu_tab_requested;
    state->menu_tab_requested = false;
    return requested;
}

bool XbRdpUsbInput_TakeMenuReverseTab(XbRdpUsbInputState *state)
{
    bool requested;

    if (state == 0) {
        return false;
    }
    requested = state->menu_reverse_tab_requested;
    state->menu_reverse_tab_requested = false;
    return requested;
}

bool XbRdpUsbInput_TakeMenuHome(XbRdpUsbInputState *state)
{
    bool requested;

    if (state == 0) {
        return false;
    }
    requested = state->menu_home_requested;
    state->menu_home_requested = false;
    return requested;
}

bool XbRdpUsbInput_TakeMenuEnd(XbRdpUsbInputState *state)
{
    bool requested;

    if (state == 0) {
        return false;
    }
    requested = state->menu_end_requested;
    state->menu_end_requested = false;
    return requested;
}

bool XbRdpUsbInput_TakeMenuMouseLeft(XbRdpUsbInputState *state, int *x, int *y)
{
    bool requested;

    if (state == 0) {
        return false;
    }
    requested = state->menu_mouse_left_requested;
    state->menu_mouse_left_requested = false;
    if (requested) {
        if (x != 0) {
            *x = state->menu_mouse_x;
        }
        if (y != 0) {
            *y = state->menu_mouse_y;
        }
    }
    return requested;
}

bool XbRdpUsbInput_TakeMenuMouseRight(XbRdpUsbInputState *state, int *x, int *y)
{
    bool requested;

    if (state == 0) {
        return false;
    }
    requested = state->menu_mouse_right_requested;
    state->menu_mouse_right_requested = false;
    if (requested) {
        if (x != 0) {
            *x = state->menu_mouse_x;
        }
        if (y != 0) {
            *y = state->menu_mouse_y;
        }
    }
    return requested;
}

int XbRdpUsbInput_TakeMenuText(XbRdpUsbInputState *state, char *dst, int dst_size)
{
    int count;

    if (state == 0 || dst == 0 || dst_size <= 0) {
        return 0;
    }
    count = state->menu_text_len;
    if (count >= dst_size) {
        count = dst_size - 1;
    }
    if (count > 0) {
        memcpy(dst, state->menu_text, (size_t)count);
    }
    dst[count] = '\0';
    state->menu_text_len = 0;
    state->menu_text[0] = '\0';
    return count;
}

int XbRdpUsbInput_LastError(const XbRdpUsbInputState *state)
{
    return state != 0 ? state->last_error : 0;
}
