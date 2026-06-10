#include <hal/debug.h>
#include <hal/video.h>
#include <lwip/debug.h>
#include <lwip/tcpip.h>
#include <nxdk/net.h>
#include <SDL.h>
#include <stdbool.h>
#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

#include "rdp_config.h"
#include "rdp_input.h"
#include "rdp_mcs.h"
#include "rdp_negotiation.h"
#include "rdp_tls.h"
#include "usb_input.h"

extern struct netif *g_pnetif;

enum {
    XBRDP_FB_MAX_WIDTH = 1920,
    XBRDP_FB_MAX_HEIGHT = 1080,
    XBRDP_DIRTY_RECT_LIST_MAX = 128,
    XBRDP_PROFILE_MAX = 8,
    XBRDP_CONNECT_PANEL_X = 24,
    XBRDP_CONNECT_PANEL_Y = 24,
    XBRDP_CONNECT_LOG_X = 48,
    XBRDP_CONNECT_LOG_Y = 150
};

#ifndef XBRDP_PROFILE_PATH
#define XBRDP_PROFILE_PATH "E:\\xbrdp_profiles.ini"
#endif

#ifndef XBRDP_PROFILE_FALLBACK_PATH
#define XBRDP_PROFILE_FALLBACK_PATH "D:\\xbrdp_profiles.ini"
#endif

#ifndef XBRDP_BUILD_REV
#define XBRDP_BUILD_REV "local"
#endif

#ifndef XBRDP_BUILD_PROFILE
#define XBRDP_BUILD_PROFILE "480p"
#endif

typedef enum XbRdpOverlayMode {
    XBRDP_OVERLAY_FULL = 0,
    XBRDP_OVERLAY_PERF = 1,
    XBRDP_OVERLAY_MINIMAL = 2,
    XBRDP_OVERLAY_HIDDEN = 3
} XbRdpOverlayMode;

typedef enum XbRdpAppState {
    XBRDP_APP_PROFILE_MENU = 0,
    XBRDP_APP_PROFILE_EDIT,
    XBRDP_APP_HELP,
    XBRDP_APP_CONNECTING,
    XBRDP_APP_SESSION,
    XBRDP_APP_DISCONNECTED
} XbRdpAppState;

typedef struct XbRdpConnectionProfile {
    char name[32];
    char host[64];
    int port;
    char domain[64];
    char username[64];
    char password[64];
    uint32_t negotiation_protocols;
} XbRdpConnectionProfile;

typedef enum XbRdpProfileEditField {
    XBRDP_EDIT_NAME = 0,
    XBRDP_EDIT_HOST,
    XBRDP_EDIT_PORT,
    XBRDP_EDIT_DOMAIN,
    XBRDP_EDIT_USERNAME,
    XBRDP_EDIT_PASSWORD,
    XBRDP_EDIT_PROTOCOLS,
    XBRDP_EDIT_FIELD_COUNT
} XbRdpProfileEditField;

typedef struct XbRdpProfileEditor {
    XbRdpConnectionProfile draft;
    int source_index;
    int field;
    bool creating;
} XbRdpProfileEditor;

typedef struct XbRdpPerfStats {
    unsigned int sample_tick;
    int last_update_count;
    int last_input_count;
    int last_pointer_count;
    unsigned long bitmap_rect_total;
    unsigned long bitmap_byte_total;
    unsigned long last_bitmap_rect_total;
    unsigned long last_bitmap_byte_total;
    XbRdpServerPduInfo last_bitmap_response;
    int last_bitmap_response_len;
    int update_per_sec;
    int input_per_sec;
    int pointer_per_sec;
    int rect_per_sec;
    int bitmap_kb_per_sec;
    unsigned long texture_full_upload_count;
    unsigned long texture_rect_upload_count;
    unsigned long read_ms_total;
    unsigned long pdu_ms_total;
    unsigned long decode_ms_total;
    unsigned long upload_ms_total;
    unsigned long render_ms_total;
    unsigned long overlay_ms_total;
    unsigned long present_ms_total;
    unsigned long last_read_ms_total;
    unsigned long last_pdu_ms_total;
    unsigned long last_decode_ms_total;
    unsigned long last_upload_ms_total;
    unsigned long last_render_ms_total;
    unsigned long last_overlay_ms_total;
    unsigned long last_present_ms_total;
    unsigned long read_budget_break_count;
    unsigned long render_frame_count;
    unsigned long render_skip_count;
    unsigned long direct_present_count;
    unsigned long direct_present_attempt_count;
    unsigned long direct_present_fail_count;
    unsigned long direct_present_idle_skip_count;
    unsigned long direct_video_rect_total;
    unsigned long direct_fast_copy_present_count;
    unsigned long last_render_frame_count;
    unsigned long last_render_skip_count;
    unsigned long last_direct_present_count;
    unsigned long last_direct_video_rect_total;
    int last_upload_width;
    int last_upload_height;
    int last_upload_full;
    int last_read_ms;
    int last_pdu_ms;
    int last_decode_ms;
    int last_upload_ms;
    int last_render_ms;
    int last_overlay_ms;
    int last_present_ms;
    int last_direct_present_ms;
    int last_direct_present_fail_reason;
    int last_direct_video_rect_count;
    int read_ms_per_sec;
    int pdu_ms_per_sec;
    int decode_ms_per_sec;
    int upload_ms_per_sec;
    int render_ms_per_sec;
    int overlay_ms_per_sec;
    int present_ms_per_sec;
    int render_per_sec;
    int render_skip_per_sec;
    int direct_present_per_sec;
    int direct_video_rect_per_sec;
    int current_read_budget_ms;
} XbRdpPerfStats;

typedef struct XbRdpVideoDiag {
    uint32_t encoder_settings;
    int adapter;
    int allow_480p;
    int allow_720p;
    int allow_1080i;
    int mode_count;
    int best_width;
    int best_height;
} XbRdpVideoDiag;

typedef struct XbRdpVideoProfile {
    const char *name;
    int display_width;
    int display_height;
    int desktop_width;
    int desktop_height;
} XbRdpVideoProfile;

typedef struct XbRdpOverlayCache {
    SDL_Texture *texture;
    int width;
    int height;
    XbRdpOverlayMode mode;
    unsigned int last_update_tick;
    bool valid;
} XbRdpOverlayCache;

typedef struct XbRdpDirtyRect {
    bool valid;
    int left;
    int top;
    int right;
    int bottom;
} XbRdpDirtyRect;

typedef struct XbRdpDirtyRectList {
    XbRdpDirtyRect rects[XBRDP_DIRTY_RECT_LIST_MAX];
    int count;
    XbRdpDirtyRect bounds;
} XbRdpDirtyRectList;

typedef struct XbRdpDirectCursorState {
    bool valid;
    int left;
    int top;
    int right;
    int bottom;
} XbRdpDirectCursorState;

typedef struct XbRdpOverlayTarget {
    SDL_Renderer *renderer;
    uint32_t *framebuffer;
    int pitch_pixels;
    bool direct;
} XbRdpOverlayTarget;

static uint32_t rdp_framebuffer[XBRDP_FB_MAX_WIDTH * XBRDP_FB_MAX_HEIGHT];
static uint32_t direct_framebuffer[XBRDP_FB_MAX_WIDTH * XBRDP_FB_MAX_HEIGHT];
static XbRdpPointerImage active_pointer;
static XbRdpPointerImage pointer_cache[XBRDP_POINTER_CACHE_SIZE];
static int g_fb_width = XBRDP_DESKTOP_WIDTH;
static int g_fb_height = XBRDP_DESKTOP_HEIGHT;
static int g_display_width = XBRDP_DISPLAY_WIDTH;
static int g_display_height = XBRDP_DISPLAY_HEIGHT;
static int g_display_requested_width = XBRDP_DISPLAY_WIDTH;
static int g_display_requested_height = XBRDP_DISPLAY_HEIGHT;
static bool g_display_fallback_used = false;
static bool g_direct_remote_fast_copy = XBRDP_DIRECT_REMOTE_FAST_COPY != 0;
static unsigned long g_render_copy_toggle_count = 0;
static unsigned int g_render_copy_notice_until = 0;
static XbRdpVideoDiag g_video_diag;

static const XbRdpVideoProfile g_video_profiles[] = {
    { "480p", 640, 480, 640, 480 },
    { "480w", 720, 480, 720, 480 },
    { "540p", 1280, 720, 960, 540 },
    { "720p", 1280, 720, 1280, 720 },
    { "1080i", 1920, 1080, 1920, 1080 }
};
static int g_video_profile_index = 0;

static const unsigned char overlay_font[] = {
#include "../.nxdk/lib/hal/font_unscii_16.h"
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

static int scale_coord(int value, int from_size, int to_size)
{
    if (from_size <= 0 || to_size <= 0) {
        return value;
    }
    return (value * to_size) / from_size;
}

static void dirty_rect_reset(XbRdpDirtyRect *rect)
{
    if (rect != NULL) {
        memset(rect, 0, sizeof(*rect));
    }
}

static void dirty_rect_add_pdu(XbRdpDirtyRect *rect, const XbRdpServerPduInfo *info)
{
    if (rect == NULL || info == NULL || !info->bitmap_has_dirty_rect) {
        return;
    }

    if (!rect->valid) {
        rect->left = info->bitmap_dirty_left;
        rect->top = info->bitmap_dirty_top;
        rect->right = info->bitmap_dirty_right;
        rect->bottom = info->bitmap_dirty_bottom;
        rect->valid = true;
        return;
    }

    if ((int)info->bitmap_dirty_left < rect->left) {
        rect->left = info->bitmap_dirty_left;
    }
    if ((int)info->bitmap_dirty_top < rect->top) {
        rect->top = info->bitmap_dirty_top;
    }
    if ((int)info->bitmap_dirty_right > rect->right) {
        rect->right = info->bitmap_dirty_right;
    }
    if ((int)info->bitmap_dirty_bottom > rect->bottom) {
        rect->bottom = info->bitmap_dirty_bottom;
    }
}

static void dirty_rect_add_bounds(XbRdpDirtyRect *rect,
                                  int left,
                                  int top,
                                  int right,
                                  int bottom)
{
    if (rect == NULL || right < left || bottom < top) {
        return;
    }

    left = clamp_int(left, 0, g_fb_width - 1);
    top = clamp_int(top, 0, g_fb_height - 1);
    right = clamp_int(right, 0, g_fb_width - 1);
    bottom = clamp_int(bottom, 0, g_fb_height - 1);
    if (right < left || bottom < top) {
        return;
    }

    if (!rect->valid) {
        rect->valid = true;
        rect->left = left;
        rect->top = top;
        rect->right = right;
        rect->bottom = bottom;
        return;
    }

    if (left < rect->left) {
        rect->left = left;
    }
    if (top < rect->top) {
        rect->top = top;
    }
    if (right > rect->right) {
        rect->right = right;
    }
    if (bottom > rect->bottom) {
        rect->bottom = bottom;
    }
}

static bool dirty_rect_intersects(const XbRdpDirtyRect *a, const XbRdpDirtyRect *b)
{
    if (a == NULL || b == NULL || !a->valid || !b->valid) {
        return false;
    }

    return a->left <= b->right &&
           a->right >= b->left &&
           a->top <= b->bottom &&
           a->bottom >= b->top;
}

static bool dirty_rect_touches_or_intersects(const XbRdpDirtyRect *a, const XbRdpDirtyRect *b)
{
    if (a == NULL || b == NULL || !a->valid || !b->valid) {
        return false;
    }

    return a->left <= b->right + 1 &&
           a->right + 1 >= b->left &&
           a->top <= b->bottom + 1 &&
           a->bottom + 1 >= b->top;
}

static unsigned long dirty_rect_area(const XbRdpDirtyRect *rect)
{
    if (rect == NULL || !rect->valid) {
        return 0;
    }
    return (unsigned long)(rect->right - rect->left + 1) *
           (unsigned long)(rect->bottom - rect->top + 1);
}

static void dirty_rect_union(XbRdpDirtyRect *dst, const XbRdpDirtyRect *src)
{
    if (dst == NULL || src == NULL || !src->valid) {
        return;
    }

    dirty_rect_add_bounds(dst, src->left, src->top, src->right, src->bottom);
}

static void dirty_rect_list_reset(XbRdpDirtyRectList *list)
{
    if (list != NULL) {
        memset(list, 0, sizeof(*list));
    }
}

static void dirty_rect_list_rebuild_bounds(XbRdpDirtyRectList *list)
{
    if (list == NULL) {
        return;
    }

    dirty_rect_reset(&list->bounds);
    for (int i = 0; i < list->count; ++i) {
        dirty_rect_union(&list->bounds, &list->rects[i]);
    }
}

static void dirty_rect_list_add_rect(XbRdpDirtyRectList *list, const XbRdpDirtyRect *rect)
{
    XbRdpDirtyRect clipped;
    int merged_index = -1;

    if (list == NULL || rect == NULL || !rect->valid) {
        return;
    }

    dirty_rect_reset(&clipped);
    dirty_rect_add_bounds(&clipped, rect->left, rect->top, rect->right, rect->bottom);
    if (!clipped.valid) {
        return;
    }

    if (clipped.left == 0 && clipped.top == 0 &&
        clipped.right == g_fb_width - 1 &&
        clipped.bottom == g_fb_height - 1) {
        list->count = 1;
        list->rects[0] = clipped;
        list->bounds = clipped;
        return;
    }

    for (int i = 0; i < list->count; ++i) {
        if (dirty_rect_touches_or_intersects(&list->rects[i], &clipped)) {
            dirty_rect_union(&list->rects[i], &clipped);
            merged_index = i;
            break;
        }
    }

    if (merged_index >= 0) {
        XbRdpDirtyRect merged = list->rects[merged_index];
        int i = 0;
        while (i < list->count) {
            if (i != merged_index &&
                dirty_rect_touches_or_intersects(&merged, &list->rects[i])) {
                int j;

                dirty_rect_union(&merged, &list->rects[i]);
                for (j = i; j < list->count - 1; ++j) {
                    list->rects[j] = list->rects[j + 1];
                }
                --list->count;
                if (i < merged_index) {
                    --merged_index;
                }
                list->rects[merged_index] = merged;
                i = 0;
                continue;
            }
            ++i;
        }
        list->rects[merged_index] = merged;
        dirty_rect_union(&list->bounds, &merged);
        return;
    }

    if (list->count < XBRDP_DIRTY_RECT_LIST_MAX) {
        list->rects[list->count++] = clipped;
        dirty_rect_union(&list->bounds, &clipped);
        return;
    }

    int best_index = 0;
    unsigned long best_growth = 0xffffffffu;
    for (int i = 0; i < list->count; ++i) {
        XbRdpDirtyRect merged = list->rects[i];
        unsigned long before = dirty_rect_area(&merged);
        unsigned long after;
        dirty_rect_union(&merged, &clipped);
        after = dirty_rect_area(&merged);
        if (after - before < best_growth) {
            best_growth = after - before;
            best_index = i;
        }
    }
    dirty_rect_union(&list->rects[best_index], &clipped);
    dirty_rect_list_rebuild_bounds(list);
}

static void dirty_rect_list_add_bounds(XbRdpDirtyRectList *list,
                                       int left,
                                       int top,
                                       int right,
                                       int bottom)
{
    XbRdpDirtyRect rect;

    dirty_rect_reset(&rect);
    dirty_rect_add_bounds(&rect, left, top, right, bottom);
    dirty_rect_list_add_rect(list, &rect);
}

static void dirty_rect_list_add_pdu(XbRdpDirtyRectList *list, const XbRdpServerPduInfo *info)
{
    XbRdpDirtyRect rect;

    if (list == NULL || info == NULL || !info->bitmap_has_dirty_rect) {
        return;
    }

    dirty_rect_reset(&rect);
    rect.valid = true;
    rect.left = info->bitmap_dirty_left;
    rect.top = info->bitmap_dirty_top;
    rect.right = info->bitmap_dirty_right;
    rect.bottom = info->bitmap_dirty_bottom;
    dirty_rect_list_add_rect(list, &rect);
}

static bool dirty_rect_list_intersects(const XbRdpDirtyRectList *list, const XbRdpDirtyRect *rect)
{
    if (list == NULL || rect == NULL || !rect->valid ||
        list->count <= 0 || !dirty_rect_intersects(&list->bounds, rect)) {
        return false;
    }

    for (int i = 0; i < list->count; ++i) {
        if (dirty_rect_intersects(&list->rects[i], rect)) {
            return true;
        }
    }
    return false;
}

static void update_video_diag(void)
{
    VIDEO_MODE mode;
    void *iterator = NULL;

    memset(&g_video_diag, 0, sizeof(g_video_diag));
    g_video_diag.encoder_settings = XVideoGetEncoderSettings();
    g_video_diag.adapter = (int)(g_video_diag.encoder_settings & VIDEO_ADAPTER_MASK);
    g_video_diag.allow_480p = (g_video_diag.encoder_settings & VIDEO_MODE_480P) != 0;
    g_video_diag.allow_720p = (g_video_diag.encoder_settings & VIDEO_MODE_720P) != 0;
    g_video_diag.allow_1080i = (g_video_diag.encoder_settings & VIDEO_MODE_1080I) != 0;

    while (XVideoListModes(&mode, 32, REFRESH_DEFAULT, &iterator)) {
        int area = mode.width * mode.height;
        int best_area = g_video_diag.best_width * g_video_diag.best_height;
        ++g_video_diag.mode_count;
        if (area > best_area) {
            g_video_diag.best_width = mode.width;
            g_video_diag.best_height = mode.height;
        }
    }
}

static int video_profile_count(void)
{
    return (int)(sizeof(g_video_profiles) / sizeof(g_video_profiles[0]));
}

static int default_video_profile_index(void)
{
#if XBRDP_VIDEO_PROFILE == XBRDP_VIDEO_PROFILE_720P
    return 3;
#elif XBRDP_VIDEO_PROFILE == XBRDP_VIDEO_PROFILE_1080I
    return 4;
#elif XBRDP_VIDEO_PROFILE == XBRDP_VIDEO_PROFILE_480W
    return 1;
#elif XBRDP_VIDEO_PROFILE == XBRDP_VIDEO_PROFILE_540P
    return 2;
#else
    return 0;
#endif
}

static const XbRdpVideoProfile *current_video_profile(void)
{
    int count = video_profile_count();

    if (g_video_profile_index < 0 || g_video_profile_index >= count) {
        g_video_profile_index = 0;
    }
    return &g_video_profiles[g_video_profile_index];
}

static const char *video_profile_name(void)
{
    return current_video_profile()->name;
}

static void cycle_video_profile(void)
{
    int count = video_profile_count();

    if (count <= 0) {
        return;
    }
    ++g_video_profile_index;
    if (g_video_profile_index >= count) {
        g_video_profile_index = 0;
    }
}

static void select_video_mode(void)
{
    const XbRdpVideoProfile *profile = current_video_profile();

    update_video_diag();
    g_fb_width = profile->desktop_width;
    g_fb_height = profile->desktop_height;
    g_display_requested_width = profile->display_width;
    g_display_requested_height = profile->display_height;
    g_display_width = profile->display_width;
    g_display_height = profile->display_height;
    g_display_fallback_used = false;

    if (!XVideoSetMode(g_display_width, g_display_height, 32, REFRESH_DEFAULT)) {
        g_display_width = 640;
        g_display_height = 480;
        g_display_fallback_used = true;
        if (!XVideoSetMode(g_display_width, g_display_height, 32, REFRESH_DEFAULT)) {
            g_display_width = profile->display_width;
            g_display_height = profile->display_height;
            g_display_fallback_used = false;
        }
    }
}

static uint16_t mouse_button_flag(uint8_t button)
{
    switch (button) {
        case SDL_BUTTON_LEFT:
            return XBRDP_POINTER_FLAG_BUTTON1;
        case SDL_BUTTON_RIGHT:
            return XBRDP_POINTER_FLAG_BUTTON2;
        case SDL_BUTTON_MIDDLE:
            return XBRDP_POINTER_FLAG_BUTTON3;
        default:
            return 0;
    }
}

static const char *menu_present_path_name(void)
{
    if (g_display_fallback_used) {
        return "sdl-fallback";
    }
    if (g_display_width == g_fb_width &&
        g_display_height == g_fb_height) {
        return "direct";
    }
    return "sdl-scale";
}

static const char *render_copy_mode_name(void)
{
    return g_direct_remote_fast_copy ? "fast" : "crisp";
}

static void toggle_render_copy_mode(unsigned int tick)
{
    g_direct_remote_fast_copy = !g_direct_remote_fast_copy;
    ++g_render_copy_toggle_count;
    g_render_copy_notice_until = tick + 1200u;
}

static void cycle_overlay_mode(XbRdpOverlayMode *mode)
{
    if (mode == NULL) {
        return;
    }
    if (*mode == XBRDP_OVERLAY_FULL) {
        *mode = XBRDP_OVERLAY_PERF;
    } else if (*mode == XBRDP_OVERLAY_PERF) {
        *mode = XBRDP_OVERLAY_MINIMAL;
    } else if (*mode == XBRDP_OVERLAY_MINIMAL) {
        *mode = XBRDP_OVERLAY_HIDDEN;
    } else {
        *mode = XBRDP_OVERLAY_FULL;
    }
}

static XbRdpOverlayMode effective_overlay_mode(bool framebuffer_has_remote,
                                               XbRdpOverlayMode requested_mode,
                                               unsigned int tick)
{
    if (!framebuffer_has_remote && requested_mode == XBRDP_OVERLAY_MINIMAL) {
        return XBRDP_OVERLAY_HIDDEN;
    }
    if (framebuffer_has_remote &&
        requested_mode == XBRDP_OVERLAY_HIDDEN &&
        g_render_copy_notice_until != 0 &&
        (int)(g_render_copy_notice_until - tick) > 0) {
        return XBRDP_OVERLAY_MINIMAL;
    }
    return requested_mode;
}

static void profile_copy_text(char *dst, size_t dst_size, const char *src)
{
    if (dst == NULL || dst_size == 0) {
        return;
    }
    if (src == NULL) {
        src = "";
    }
    strncpy(dst, src, dst_size - 1);
    dst[dst_size - 1] = '\0';
}

static void profile_init_default(XbRdpConnectionProfile *profile)
{
    if (profile == NULL) {
        return;
    }

    memset(profile, 0, sizeof(*profile));
    profile_copy_text(profile->name, sizeof(profile->name), "Default");
    profile_copy_text(profile->host, sizeof(profile->host), XBRDP_SERVER_HOST);
    profile->port = XBRDP_SERVER_PORT;
    profile_copy_text(profile->domain, sizeof(profile->domain), XBRDP_DOMAIN);
    profile_copy_text(profile->username, sizeof(profile->username), XBRDP_USERNAME);
    profile_copy_text(profile->password, sizeof(profile->password), XBRDP_PASSWORD);
    profile->negotiation_protocols = XBRDP_NEGOTIATION_PROTOCOLS;
}

static void profile_init_blank(XbRdpConnectionProfile *profile, const char *name)
{
    if (profile == NULL) {
        return;
    }

    memset(profile, 0, sizeof(*profile));
    profile_copy_text(profile->name, sizeof(profile->name), name);
    profile->port = XBRDP_SERVER_PORT;
    profile->negotiation_protocols = XBRDP_NEGOTIATION_PROTOCOLS;
}

static char *profile_trim(char *text)
{
    char *end;

    if (text == NULL) {
        return NULL;
    }
    while (*text != '\0' && isspace((unsigned char)*text)) {
        ++text;
    }
    end = text + strlen(text);
    while (end > text && isspace((unsigned char)end[-1])) {
        --end;
    }
    *end = '\0';
    return text;
}

static bool profile_is_usable(const XbRdpConnectionProfile *profile)
{
    return profile != NULL &&
           profile->host[0] != '\0' &&
           profile->port > 0 &&
           profile->port <= 65535;
}

static bool profile_store_append(XbRdpConnectionProfile *profiles,
                                 int max_profiles,
                                 int *profile_count,
                                 const XbRdpConnectionProfile *profile)
{
    if (profiles == NULL ||
        profile_count == NULL ||
        profile == NULL ||
        *profile_count >= max_profiles ||
        !profile_is_usable(profile)) {
        return false;
    }

    profiles[*profile_count] = *profile;
    ++(*profile_count);
    return true;
}

static bool profile_store_load_path(const char *path,
                                    XbRdpConnectionProfile *profiles,
                                    int max_profiles,
                                    int *profile_count)
{
    FILE *file;
    char line[192];
    XbRdpConnectionProfile current;
    bool have_current = false;
    int count = 0;

    if (path == NULL || profiles == NULL || profile_count == NULL) {
        return false;
    }

    file = fopen(path, "r");
    if (file == NULL) {
        return false;
    }

    while (fgets(line, sizeof(line), file) != NULL) {
        char *text = profile_trim(line);
        char *equals;
        char *key;
        char *value;

        if (text == NULL || text[0] == '\0' || text[0] == '#' || text[0] == ';') {
            continue;
        }

        if (strcmp(text, "[profile]") == 0) {
            if (have_current) {
                profile_store_append(profiles, max_profiles, &count, &current);
            }
            profile_init_blank(&current, "Profile");
            have_current = true;
            continue;
        }

        if (!have_current) {
            continue;
        }

        equals = strchr(text, '=');
        if (equals == NULL) {
            continue;
        }
        *equals = '\0';
        key = profile_trim(text);
        value = profile_trim(equals + 1);
        if (key == NULL || value == NULL) {
            continue;
        }

        if (strcmp(key, "name") == 0) {
            profile_copy_text(current.name, sizeof(current.name), value);
        } else if (strcmp(key, "host") == 0) {
            profile_copy_text(current.host, sizeof(current.host), value);
        } else if (strcmp(key, "port") == 0) {
            current.port = atoi(value);
        } else if (strcmp(key, "domain") == 0) {
            profile_copy_text(current.domain, sizeof(current.domain), value);
        } else if (strcmp(key, "username") == 0) {
            profile_copy_text(current.username, sizeof(current.username), value);
        } else if (strcmp(key, "password") == 0) {
            profile_copy_text(current.password, sizeof(current.password), value);
        } else if (strcmp(key, "protocols") == 0) {
            current.negotiation_protocols = (uint32_t)strtoul(value, NULL, 0);
        }
    }

    if (have_current) {
        profile_store_append(profiles, max_profiles, &count, &current);
    }

    fclose(file);
    *profile_count = count;
    return count > 0;
}

static bool profile_store_save_path(const char *path,
                                    const XbRdpConnectionProfile *profiles,
                                    int profile_count)
{
    FILE *file;

    if (path == NULL || profiles == NULL || profile_count <= 0) {
        return false;
    }

    file = fopen(path, "w");
    if (file == NULL) {
        return false;
    }

    fprintf(file, "# OGXB RDP profiles v1\n");
    for (int i = 0; i < profile_count; ++i) {
        fprintf(file, "\n[profile]\n");
        fprintf(file, "name=%s\n", profiles[i].name);
        fprintf(file, "host=%s\n", profiles[i].host);
        fprintf(file, "port=%d\n", profiles[i].port);
        fprintf(file, "domain=%s\n", profiles[i].domain);
        fprintf(file, "username=%s\n", profiles[i].username);
        fprintf(file, "password=%s\n", profiles[i].password);
        fprintf(file, "protocols=0x%08lx\n",
                (unsigned long)profiles[i].negotiation_protocols);
    }

    fclose(file);
    return true;
}

static bool profile_store_load(XbRdpConnectionProfile *profiles,
                               int max_profiles,
                               int *profile_count,
                               char *message,
                               size_t message_size)
{
    if (profile_store_load_path(XBRDP_PROFILE_PATH,
                                profiles,
                                max_profiles,
                                profile_count)) {
        snprintf(message, message_size, "Loaded profiles from E:");
        return true;
    }

    if (profile_store_load_path(XBRDP_PROFILE_FALLBACK_PATH,
                                profiles,
                                max_profiles,
                                profile_count)) {
        snprintf(message, message_size, "Loaded fallback profiles from D:");
        return true;
    }

    if (profile_count != NULL) {
        *profile_count = 1;
    }
    profile_init_default(&profiles[0]);
    if (profile_store_save_path(XBRDP_PROFILE_PATH, profiles, 1)) {
        snprintf(message, message_size, "Seeded E:\\xbrdp_profiles.ini");
    } else {
        snprintf(message, message_size, "Using built-in default profile");
    }
    return false;
}

static void profile_move_selection(int *selected_profile,
                                   int profile_count,
                                   int delta)
{
    int selected;

    if (selected_profile == NULL || profile_count <= 0 || delta == 0) {
        return;
    }

    selected = *selected_profile + delta;
    while (selected < 0) {
        selected += profile_count;
    }
    while (selected >= profile_count) {
        selected -= profile_count;
    }
    *selected_profile = selected;
}

static const char *profile_edit_field_name(int field)
{
    switch (field) {
        case XBRDP_EDIT_NAME:
            return "Name";
        case XBRDP_EDIT_HOST:
            return "Host";
        case XBRDP_EDIT_PORT:
            return "Port";
        case XBRDP_EDIT_DOMAIN:
            return "Domain";
        case XBRDP_EDIT_USERNAME:
            return "Username";
        case XBRDP_EDIT_PASSWORD:
            return "Password";
        case XBRDP_EDIT_PROTOCOLS:
            return "Protocols";
        default:
            return "Field";
    }
}

static void profile_editor_begin(XbRdpProfileEditor *editor,
                                 const XbRdpConnectionProfile *profile,
                                 int source_index,
                                 bool creating)
{
    if (editor == NULL) {
        return;
    }

    memset(editor, 0, sizeof(*editor));
    if (profile != NULL) {
        editor->draft = *profile;
    } else {
        profile_init_blank(&editor->draft, "New Profile");
        profile_copy_text(editor->draft.host, sizeof(editor->draft.host), XBRDP_SERVER_HOST);
        profile_copy_text(editor->draft.username,
                          sizeof(editor->draft.username),
                          XBRDP_USERNAME);
        profile_copy_text(editor->draft.domain, sizeof(editor->draft.domain), XBRDP_DOMAIN);
        profile_copy_text(editor->draft.password,
                          sizeof(editor->draft.password),
                          XBRDP_PASSWORD);
    }
    editor->source_index = source_index;
    editor->field = creating ? XBRDP_EDIT_NAME : XBRDP_EDIT_HOST;
    editor->creating = creating;
}

static void profile_editor_move_field(XbRdpProfileEditor *editor, int delta)
{
    int field;

    if (editor == NULL || delta == 0) {
        return;
    }

    field = editor->field + delta;
    while (field < 0) {
        field += XBRDP_EDIT_FIELD_COUNT;
    }
    while (field >= XBRDP_EDIT_FIELD_COUNT) {
        field -= XBRDP_EDIT_FIELD_COUNT;
    }
    editor->field = field;
}

static void profile_editor_set_field(XbRdpProfileEditor *editor, int field)
{
    if (editor == NULL) {
        return;
    }
    editor->field = clamp_int(field, 0, XBRDP_EDIT_FIELD_COUNT - 1);
}

static char *profile_editor_field_text(XbRdpProfileEditor *editor,
                                       size_t *capacity)
{
    if (capacity != NULL) {
        *capacity = 0;
    }
    if (editor == NULL) {
        return NULL;
    }

    switch (editor->field) {
        case XBRDP_EDIT_NAME:
            if (capacity != NULL) {
                *capacity = sizeof(editor->draft.name);
            }
            return editor->draft.name;
        case XBRDP_EDIT_HOST:
            if (capacity != NULL) {
                *capacity = sizeof(editor->draft.host);
            }
            return editor->draft.host;
        case XBRDP_EDIT_DOMAIN:
            if (capacity != NULL) {
                *capacity = sizeof(editor->draft.domain);
            }
            return editor->draft.domain;
        case XBRDP_EDIT_USERNAME:
            if (capacity != NULL) {
                *capacity = sizeof(editor->draft.username);
            }
            return editor->draft.username;
        case XBRDP_EDIT_PASSWORD:
            if (capacity != NULL) {
                *capacity = sizeof(editor->draft.password);
            }
            return editor->draft.password;
        default:
            return NULL;
    }
}

static void profile_editor_field_value(const XbRdpProfileEditor *editor,
                                       int field,
                                       char *dst,
                                       size_t dst_size)
{
    if (dst == NULL || dst_size == 0) {
        return;
    }

    dst[0] = '\0';
    if (editor == NULL) {
        return;
    }

    switch (field) {
        case XBRDP_EDIT_NAME:
            profile_copy_text(dst, dst_size, editor->draft.name);
            break;
        case XBRDP_EDIT_HOST:
            profile_copy_text(dst, dst_size, editor->draft.host);
            break;
        case XBRDP_EDIT_PORT:
            snprintf(dst, dst_size, "%d", editor->draft.port);
            break;
        case XBRDP_EDIT_DOMAIN:
            profile_copy_text(dst, dst_size, editor->draft.domain);
            break;
        case XBRDP_EDIT_USERNAME:
            profile_copy_text(dst, dst_size, editor->draft.username);
            break;
        case XBRDP_EDIT_PASSWORD:
            if (editor->draft.password[0] == '\0') {
                profile_copy_text(dst, dst_size, "");
            } else {
                size_t count = strlen(editor->draft.password);
                if (count >= dst_size) {
                    count = dst_size - 1;
                }
                memset(dst, '*', count);
                dst[count] = '\0';
            }
            break;
        case XBRDP_EDIT_PROTOCOLS:
            snprintf(dst, dst_size, "0x%08lx",
                     (unsigned long)editor->draft.negotiation_protocols);
            break;
        default:
            break;
    }
}

static void profile_editor_append_text(XbRdpProfileEditor *editor, const char *text)
{
    char *field_text;
    size_t capacity = 0;

    if (editor == NULL || text == NULL || text[0] == '\0') {
        return;
    }

    if (editor->field == XBRDP_EDIT_PORT) {
        int value = editor->draft.port;
        for (const char *ch = text; *ch != '\0'; ++ch) {
            if (*ch >= '0' && *ch <= '9') {
                value = value * 10 + (*ch - '0');
                if (value > 65535) {
                    value = 65535;
                }
            }
        }
        editor->draft.port = value;
        return;
    }

    if (editor->field == XBRDP_EDIT_PROTOCOLS) {
        for (const char *ch = text; *ch != '\0'; ++ch) {
            if (isxdigit((unsigned char)*ch)) {
                uint32_t nibble;
                if (*ch >= '0' && *ch <= '9') {
                    nibble = (uint32_t)(*ch - '0');
                } else if (*ch >= 'a' && *ch <= 'f') {
                    nibble = (uint32_t)(*ch - 'a' + 10);
                } else {
                    nibble = (uint32_t)(*ch - 'A' + 10);
                }
                editor->draft.negotiation_protocols =
                    (editor->draft.negotiation_protocols << 4) | nibble;
            }
        }
        return;
    }

    field_text = profile_editor_field_text(editor, &capacity);
    if (field_text != NULL && capacity > 0) {
        size_t len = strlen(field_text);
        while (*text != '\0' && len + 1 < capacity) {
            field_text[len++] = *text++;
        }
        field_text[len] = '\0';
    }
}

static void profile_editor_backspace(XbRdpProfileEditor *editor)
{
    char *field_text;
    size_t capacity = 0;

    if (editor == NULL) {
        return;
    }

    if (editor->field == XBRDP_EDIT_PORT) {
        editor->draft.port /= 10;
        return;
    }

    if (editor->field == XBRDP_EDIT_PROTOCOLS) {
        editor->draft.negotiation_protocols >>= 4;
        return;
    }

    field_text = profile_editor_field_text(editor, &capacity);
    if (field_text != NULL) {
        size_t len = strlen(field_text);
        if (len > 0) {
            field_text[len - 1] = '\0';
        }
    }
}

static void profile_editor_clear_field(XbRdpProfileEditor *editor)
{
    char *field_text;
    size_t capacity = 0;

    if (editor == NULL) {
        return;
    }

    if (editor->field == XBRDP_EDIT_PORT) {
        editor->draft.port = 0;
        return;
    }
    if (editor->field == XBRDP_EDIT_PROTOCOLS) {
        editor->draft.negotiation_protocols = 0;
        return;
    }

    field_text = profile_editor_field_text(editor, &capacity);
    if (field_text != NULL && capacity > 0) {
        field_text[0] = '\0';
    }
}

static bool profile_editor_commit(XbRdpProfileEditor *editor,
                                  XbRdpConnectionProfile *profiles,
                                  int max_profiles,
                                  int *profile_count,
                                  int *selected_profile,
                                  char *message,
                                  size_t message_size)
{
    if (editor == NULL ||
        profiles == NULL ||
        profile_count == NULL ||
        selected_profile == NULL) {
        return false;
    }

    if (editor->draft.name[0] == '\0') {
        profile_copy_text(editor->draft.name, sizeof(editor->draft.name), "Profile");
    }
    if (!profile_is_usable(&editor->draft)) {
        snprintf(message, message_size, "Host and port are required");
        return false;
    }

    if (editor->creating || editor->source_index < 0 ||
        editor->source_index >= *profile_count) {
        if (*profile_count >= max_profiles) {
            snprintf(message, message_size, "Profile list is full");
            return false;
        }
        profiles[*profile_count] = editor->draft;
        *selected_profile = *profile_count;
        ++(*profile_count);
    } else {
        profiles[editor->source_index] = editor->draft;
        *selected_profile = editor->source_index;
    }
    snprintf(message, message_size, "Profile saved");
    return true;
}

static bool profile_delete_selected(XbRdpConnectionProfile *profiles,
                                    int *profile_count,
                                    int *selected_profile)
{
    int index;

    if (profiles == NULL ||
        profile_count == NULL ||
        selected_profile == NULL ||
        *profile_count <= 0) {
        return false;
    }

    index = *selected_profile;
    if (index < 0 || index >= *profile_count) {
        return false;
    }

    for (int i = index; i + 1 < *profile_count; ++i) {
        profiles[i] = profiles[i + 1];
    }
    --(*profile_count);
    if (*profile_count <= 0) {
        profile_init_default(&profiles[0]);
        *profile_count = 1;
        *selected_profile = 0;
    } else if (*selected_profile >= *profile_count) {
        *selected_profile = *profile_count - 1;
    }
    return true;
}

static const char *app_state_name(XbRdpAppState state)
{
    switch (state) {
        case XBRDP_APP_PROFILE_MENU:
            return "menu";
        case XBRDP_APP_PROFILE_EDIT:
            return "edit";
        case XBRDP_APP_HELP:
            return "help";
        case XBRDP_APP_CONNECTING:
            return "connecting";
        case XBRDP_APP_SESSION:
            return "session";
        case XBRDP_APP_DISCONNECTED:
            return "disconnected";
        default:
            return "unknown";
    }
}

static bool handle_local_keydown(SDL_Scancode scancode,
                                 XbRdpOverlayMode *overlay_mode,
                                 XbRdpUsbInputState *usb_input,
                                 unsigned int tick)
{
    switch (scancode) {
        case SDL_SCANCODE_F8:
            toggle_render_copy_mode(tick);
            return true;
        case SDL_SCANCODE_F9:
            XbRdpUsbInput_AdjustMouseSpeed(usb_input, -25);
            return true;
        case SDL_SCANCODE_F10:
            XbRdpUsbInput_AdjustMouseSpeed(usb_input, 25);
            return true;
        case SDL_SCANCODE_F11:
            XbRdpUsbInput_ResetMouseSpeed(usb_input);
            return true;
        case SDL_SCANCODE_F12:
            cycle_overlay_mode(overlay_mode);
            return true;
        default:
            return false;
    }
}

static bool is_local_key(SDL_Scancode scancode)
{
    return scancode == SDL_SCANCODE_F7 ||
           scancode == SDL_SCANCODE_F8 ||
           scancode == SDL_SCANCODE_F9 ||
           scancode == SDL_SCANCODE_F10 ||
           scancode == SDL_SCANCODE_F11 ||
           scancode == SDL_SCANCODE_F12;
}

static void perf_stats_init(XbRdpPerfStats *stats, unsigned int tick)
{
    if (stats == NULL) {
        return;
    }
    memset(stats, 0, sizeof(*stats));
    stats->sample_tick = tick;
}

static void perf_stats_note_packet(XbRdpPerfStats *stats,
                                   const XbRdpTlsMcsResult *tls_mcs,
                                   XbRdpTlsStatus read_status)
{
    if (stats == NULL || tls_mcs == NULL || read_status != XBRDP_TLS_OK) {
        return;
    }
    if (tls_mcs->server_response.kind == XBRDP_SERVER_PDU_UPDATE &&
        tls_mcs->server_response.bitmap_rect_count > 0) {
        stats->bitmap_rect_total += tls_mcs->server_response.bitmap_rect_count;
        if (tls_mcs->server_response_len > 0) {
            stats->bitmap_byte_total += (unsigned long)tls_mcs->server_response_len;
        }
        stats->last_bitmap_response = tls_mcs->server_response;
        stats->last_bitmap_response_len = tls_mcs->server_response_len;
        stats->decode_ms_total += tls_mcs->server_response.bitmap_decode_ms;
        stats->last_decode_ms = tls_mcs->server_response.bitmap_decode_ms;
    }
}

static void perf_stats_note_read(XbRdpPerfStats *stats,
                                 const XbRdpTlsMcsResult *tls_mcs,
                                 XbRdpTlsStatus read_status,
                                 unsigned int elapsed_ms)
{
    unsigned int decode_ms = 0;
    unsigned int pdu_ms = 0;

    if (stats == NULL || read_status != XBRDP_TLS_OK) {
        return;
    }

    if (tls_mcs != NULL &&
        tls_mcs->server_response.kind == XBRDP_SERVER_PDU_UPDATE) {
        decode_ms = tls_mcs->server_response.bitmap_decode_ms;
    }
    if (tls_mcs != NULL && tls_mcs->last_pdu_process_ms > 0) {
        pdu_ms = (unsigned int)tls_mcs->last_pdu_process_ms;
    }
    if (pdu_ms > elapsed_ms) {
        pdu_ms = elapsed_ms;
    }
    if (decode_ms > pdu_ms) {
        decode_ms = pdu_ms;
    }

    elapsed_ms -= pdu_ms;
    stats->read_ms_total += elapsed_ms;
    stats->last_read_ms = (int)elapsed_ms;
    stats->pdu_ms_total += pdu_ms - decode_ms;
    stats->last_pdu_ms = (int)(pdu_ms - decode_ms);
}

static void perf_stats_sample(XbRdpPerfStats *stats,
                              const XbRdpTlsMcsResult *tls_mcs,
                              unsigned int tick)
{
    unsigned int elapsed;

    if (stats == NULL || tls_mcs == NULL) {
        return;
    }

    elapsed = tick - stats->sample_tick;
    if (elapsed < 1000u) {
        return;
    }

    stats->update_per_sec =
        ((tls_mcs->update_pdu_count - stats->last_update_count) * 1000) / (int)elapsed;
    stats->input_per_sec =
        ((tls_mcs->input_event_count - stats->last_input_count) * 1000) / (int)elapsed;
    stats->pointer_per_sec =
        ((tls_mcs->pointer_update_count - stats->last_pointer_count) * 1000) / (int)elapsed;
    stats->rect_per_sec =
        (int)(((stats->bitmap_rect_total - stats->last_bitmap_rect_total) * 1000u) / elapsed);
    stats->bitmap_kb_per_sec =
        (int)((((stats->bitmap_byte_total - stats->last_bitmap_byte_total) * 1000u) /
               elapsed) /
              1024u);
    stats->read_ms_per_sec =
        (int)(((stats->read_ms_total - stats->last_read_ms_total) * 1000u) / elapsed);
    stats->pdu_ms_per_sec =
        (int)(((stats->pdu_ms_total - stats->last_pdu_ms_total) * 1000u) / elapsed);
    stats->decode_ms_per_sec =
        (int)(((stats->decode_ms_total - stats->last_decode_ms_total) * 1000u) / elapsed);
    stats->upload_ms_per_sec =
        (int)(((stats->upload_ms_total - stats->last_upload_ms_total) * 1000u) / elapsed);
    stats->render_ms_per_sec =
        (int)(((stats->render_ms_total - stats->last_render_ms_total) * 1000u) / elapsed);
    stats->overlay_ms_per_sec =
        (int)(((stats->overlay_ms_total - stats->last_overlay_ms_total) * 1000u) / elapsed);
    stats->present_ms_per_sec =
        (int)(((stats->present_ms_total - stats->last_present_ms_total) * 1000u) / elapsed);
    stats->render_per_sec =
        (int)(((stats->render_frame_count - stats->last_render_frame_count) * 1000u) / elapsed);
    stats->render_skip_per_sec =
        (int)(((stats->render_skip_count - stats->last_render_skip_count) * 1000u) / elapsed);
    stats->direct_present_per_sec =
        (int)(((stats->direct_present_count - stats->last_direct_present_count) * 1000u) / elapsed);
    stats->direct_video_rect_per_sec =
        (int)(((stats->direct_video_rect_total - stats->last_direct_video_rect_total) * 1000u) / elapsed);

    stats->sample_tick = tick;
    stats->last_update_count = tls_mcs->update_pdu_count;
    stats->last_input_count = tls_mcs->input_event_count;
    stats->last_pointer_count = tls_mcs->pointer_update_count;
    stats->last_bitmap_rect_total = stats->bitmap_rect_total;
    stats->last_bitmap_byte_total = stats->bitmap_byte_total;
    stats->last_read_ms_total = stats->read_ms_total;
    stats->last_pdu_ms_total = stats->pdu_ms_total;
    stats->last_decode_ms_total = stats->decode_ms_total;
    stats->last_upload_ms_total = stats->upload_ms_total;
    stats->last_render_ms_total = stats->render_ms_total;
    stats->last_overlay_ms_total = stats->overlay_ms_total;
    stats->last_present_ms_total = stats->present_ms_total;
    stats->last_render_frame_count = stats->render_frame_count;
    stats->last_render_skip_count = stats->render_skip_count;
    stats->last_direct_present_count = stats->direct_present_count;
    stats->last_direct_video_rect_total = stats->direct_video_rect_total;
}

static void perf_stats_note_texture_upload(XbRdpPerfStats *stats,
                                           bool full_upload,
                                           int width,
                                           int height,
                                           unsigned int elapsed_ms)
{
    if (stats == NULL) {
        return;
    }

    if (full_upload) {
        ++stats->texture_full_upload_count;
    } else {
        ++stats->texture_rect_upload_count;
    }
    stats->last_upload_width = width;
    stats->last_upload_height = height;
    stats->last_upload_full = full_upload ? 1 : 0;
    stats->upload_ms_total += elapsed_ms;
    stats->last_upload_ms = (int)elapsed_ms;
}

static void perf_stats_note_read_budget_break(XbRdpPerfStats *stats)
{
    if (stats != NULL) {
        ++stats->read_budget_break_count;
    }
}

static void perf_stats_note_read_budget(XbRdpPerfStats *stats, int budget_ms)
{
    if (stats != NULL) {
        stats->current_read_budget_ms = budget_ms;
    }
}

static void perf_stats_note_render(XbRdpPerfStats *stats,
                                   unsigned int elapsed_ms,
                                   unsigned int overlay_ms,
                                   unsigned int present_ms)
{
    if (stats == NULL) {
        return;
    }
    ++stats->render_frame_count;
    stats->render_ms_total += elapsed_ms;
    stats->overlay_ms_total += overlay_ms;
    stats->present_ms_total += present_ms;
    stats->last_render_ms = (int)elapsed_ms;
    stats->last_overlay_ms = (int)overlay_ms;
    stats->last_present_ms = (int)present_ms;
}

static void perf_stats_note_render_skip(XbRdpPerfStats *stats)
{
    if (stats != NULL) {
        ++stats->render_skip_count;
    }
}

static void perf_stats_note_direct_present(XbRdpPerfStats *stats,
                                           unsigned int elapsed_ms,
                                           int video_rect_count)
{
    if (stats == NULL) {
        return;
    }
    ++stats->direct_present_count;
    if (video_rect_count > 0) {
        stats->direct_video_rect_total += (unsigned long)video_rect_count;
    }
    stats->last_direct_video_rect_count = video_rect_count;
    stats->last_direct_present_ms = (int)elapsed_ms;
    stats->last_direct_present_fail_reason = 0;
}

static void perf_stats_note_direct_attempt(XbRdpPerfStats *stats)
{
    if (stats != NULL) {
        ++stats->direct_present_attempt_count;
    }
}

static void perf_stats_note_direct_fail(XbRdpPerfStats *stats, int reason)
{
    if (stats != NULL) {
        ++stats->direct_present_fail_count;
        stats->last_direct_present_fail_reason = reason;
    }
}

static void perf_stats_note_direct_idle_skip(XbRdpPerfStats *stats)
{
    if (stats != NULL) {
        ++stats->direct_present_idle_skip_count;
    }
}

static XbRdpTlsStatus handle_input_event(const SDL_Event *e,
                                         XbRdpSession *session,
                                         XbRdpTlsMcsResult *tls_mcs,
                                         int *pointer_x,
                                         int *pointer_y)
{
    if (e == NULL || session == NULL || pointer_x == NULL || pointer_y == NULL) {
        return XBRDP_TLS_OK;
    }

    switch (e->type) {
        case SDL_MOUSEMOTION:
            if (e->motion.xrel != 0 || e->motion.yrel != 0) {
                *pointer_x = clamp_int(*pointer_x + e->motion.xrel, 0, g_fb_width - 1);
                *pointer_y = clamp_int(*pointer_y + e->motion.yrel, 0, g_fb_height - 1);
            } else {
                *pointer_x = clamp_int(scale_coord(e->motion.x,
                                                    g_display_width,
                                                    g_fb_width),
                                       0,
                                       g_fb_width - 1);
                *pointer_y = clamp_int(scale_coord(e->motion.y,
                                                    g_display_height,
                                                    g_fb_height),
                                       0,
                                       g_fb_height - 1);
            }
            return XbRdp_SessionSendPointerEvent(session,
                                                 XBRDP_POINTER_FLAG_MOVE,
                                                 (uint16_t)*pointer_x,
                                                 (uint16_t)*pointer_y,
                                                 tls_mcs);

        case SDL_MOUSEBUTTONDOWN:
        case SDL_MOUSEBUTTONUP: {
            uint16_t flags = mouse_button_flag(e->button.button);

            if (flags == 0) {
                return XBRDP_TLS_OK;
            }
            *pointer_x = clamp_int(scale_coord(e->button.x,
                                                g_display_width,
                                                g_fb_width),
                                   0,
                                   g_fb_width - 1);
            *pointer_y = clamp_int(scale_coord(e->button.y,
                                                g_display_height,
                                                g_fb_height),
                                   0,
                                   g_fb_height - 1);
            if (e->type == SDL_MOUSEBUTTONDOWN) {
                flags |= XBRDP_POINTER_FLAG_DOWN;
            }
            return XbRdp_SessionSendPointerEvent(session,
                                                 flags,
                                                 (uint16_t)*pointer_x,
                                                 (uint16_t)*pointer_y,
                                                 tls_mcs);
        }

        case SDL_MOUSEWHEEL: {
            int wheel = e->wheel.y;

            if (wheel != 0) {
                uint16_t rotation = wheel > 0 ? 0x0078u : 0x0188u;
                return XbRdp_SessionSendPointerEvent(
                    session,
                    (uint16_t)(XBRDP_POINTER_FLAG_WHEEL | rotation),
                    (uint16_t)*pointer_x,
                    (uint16_t)*pointer_y,
                    tls_mcs);
            }
            return XBRDP_TLS_OK;
        }

        case SDL_KEYDOWN:
        case SDL_KEYUP: {
            uint16_t key_code = 0;
            uint16_t flags = 0;
            bool extended = false;

            if (e->key.repeat != 0 ||
                !XbRdp_MapUsbKeyUsage((uint16_t)e->key.keysym.scancode, &key_code, &extended)) {
                return XBRDP_TLS_OK;
            }

            flags = e->type == SDL_KEYDOWN ? XBRDP_KEYBOARD_FLAG_DOWN : XBRDP_KEYBOARD_FLAG_RELEASE;
            if (extended) {
                flags |= XBRDP_KEYBOARD_FLAG_EXTENDED;
            }
            return XbRdp_SessionSendKeyboardEvent(session, flags, key_code, tls_mcs);
        }

        default:
            break;
    }
    return XBRDP_TLS_OK;
}

static bool local_button_hit(int display_x,
                             int display_y,
                             int x,
                             int y,
                             int width,
                             int height)
{
    int fb_x = scale_coord(display_x, g_display_width, g_fb_width);
    int fb_y = scale_coord(display_y, g_display_height, g_fb_height);
    return fb_x >= x && fb_x < x + width &&
           fb_y >= y && fb_y < y + height;
}

static bool local_pointer_hit(int pointer_x,
                              int pointer_y,
                              int x,
                              int y,
                              int width,
                              int height)
{
    return pointer_x >= x && pointer_x < x + width &&
           pointer_y >= y && pointer_y < y + height;
}

static int profile_index_at_pointer(int pointer_y,
                                    int selected_profile,
                                    int profile_count)
{
    int first_profile = selected_profile - 1;

    if (profile_count <= 0) {
        return -1;
    }
    if (first_profile < 0) {
        first_profile = 0;
    }
    if (first_profile + 3 > profile_count) {
        first_profile = profile_count - 3;
    }
    if (first_profile < 0) {
        first_profile = 0;
    }

    for (int i = 0; i < 3 && first_profile + i < profile_count; ++i) {
        int row_y = 208 + i * 24;
        if (pointer_y >= row_y - 2 && pointer_y < row_y + 20) {
            return first_profile + i;
        }
    }
    return -1;
}

static int edit_field_at_pointer(int pointer_y)
{
    for (int i = 0; i < XBRDP_EDIT_FIELD_COUNT; ++i) {
        int row_y = 208 + i * 24;
        if (pointer_y >= row_y - 2 && pointer_y < row_y + 20) {
            return i;
        }
    }
    return -1;
}

static bool handle_menu_event(const SDL_Event *e,
                              XbRdpAppState *app_state,
                              bool *connect_requested,
                              int *menu_move_delta,
                              bool *save_requested,
                              bool *reload_requested,
                              bool *video_requested,
                              bool *edit_requested,
                              bool *new_requested,
                              bool *delete_requested,
                              bool *help_requested)
{
    if (e == NULL ||
        app_state == NULL ||
        connect_requested == NULL ||
        menu_move_delta == NULL ||
        save_requested == NULL ||
        reload_requested == NULL ||
        video_requested == NULL ||
        edit_requested == NULL ||
        new_requested == NULL ||
        delete_requested == NULL ||
        help_requested == NULL) {
        return false;
    }

    if (e->type == SDL_KEYDOWN && e->key.repeat == 0) {
        SDL_Scancode scancode = e->key.keysym.scancode;
        if (*app_state == XBRDP_APP_HELP) {
            if (scancode == SDL_SCANCODE_ESCAPE ||
                scancode == SDL_SCANCODE_F1 ||
                scancode == SDL_SCANCODE_RETURN ||
                scancode == SDL_SCANCODE_KP_ENTER ||
                scancode == SDL_SCANCODE_SPACE) {
                *app_state = XBRDP_APP_PROFILE_MENU;
                return true;
            }
        }
        if (*app_state == XBRDP_APP_PROFILE_MENU) {
            if (scancode == SDL_SCANCODE_UP) {
                *menu_move_delta = -1;
                return true;
            }
            if (scancode == SDL_SCANCODE_DOWN) {
                *menu_move_delta = 1;
                return true;
            }
            if (scancode == SDL_SCANCODE_F5) {
                *save_requested = true;
                return true;
            }
            if (scancode == SDL_SCANCODE_F6) {
                *reload_requested = true;
                return true;
            }
            if (scancode == SDL_SCANCODE_F7) {
                *video_requested = true;
                return true;
            }
            if (scancode == SDL_SCANCODE_F2) {
                *edit_requested = true;
                return true;
            }
            if (scancode == SDL_SCANCODE_F3) {
                *new_requested = true;
                return true;
            }
            if (scancode == SDL_SCANCODE_DELETE) {
                *delete_requested = true;
                return true;
            }
            if (scancode == SDL_SCANCODE_F1) {
                *help_requested = true;
                return true;
            }
        }
        if (scancode == SDL_SCANCODE_RETURN ||
            scancode == SDL_SCANCODE_KP_ENTER ||
            scancode == SDL_SCANCODE_SPACE) {
            if (*app_state == XBRDP_APP_PROFILE_MENU ||
                *app_state == XBRDP_APP_DISCONNECTED) {
                *connect_requested = true;
                return true;
            }
        }
        if (scancode == SDL_SCANCODE_ESCAPE &&
            *app_state == XBRDP_APP_DISCONNECTED) {
            *app_state = XBRDP_APP_PROFILE_MENU;
            return true;
        }
    }

    if (e->type == SDL_MOUSEBUTTONDOWN &&
        e->button.button == SDL_BUTTON_LEFT &&
        *app_state == XBRDP_APP_HELP) {
        *app_state = XBRDP_APP_PROFILE_MENU;
        return true;
    }

    if (e->type == SDL_MOUSEBUTTONDOWN &&
        e->button.button == SDL_BUTTON_RIGHT &&
        *app_state == XBRDP_APP_HELP) {
        *app_state = XBRDP_APP_PROFILE_MENU;
        return true;
    }

    if (e->type == SDL_MOUSEBUTTONDOWN &&
        e->button.button == SDL_BUTTON_LEFT &&
        (*app_state == XBRDP_APP_PROFILE_MENU ||
         *app_state == XBRDP_APP_DISCONNECTED)) {
        if (local_button_hit(e->button.x, e->button.y, 72, 400, 148, 24)) {
            *connect_requested = true;
            return true;
        }
        if (*app_state == XBRDP_APP_PROFILE_MENU &&
            local_button_hit(e->button.x, e->button.y, 232, 400, 148, 24)) {
            *edit_requested = true;
            return true;
        }
        if (*app_state == XBRDP_APP_PROFILE_MENU &&
            local_button_hit(e->button.x, e->button.y, 392, 400, 148, 24)) {
            *help_requested = true;
            return true;
        }
    }

    return false;
}

static char sdl_key_to_text_char(const SDL_Keysym *keysym)
{
    SDL_Keycode sym;

    if (keysym == NULL) {
        return '\0';
    }
    if ((keysym->mod & (KMOD_CTRL | KMOD_ALT | KMOD_GUI)) != 0) {
        return '\0';
    }

    sym = keysym->sym;
    if (sym >= 32 && sym <= 126) {
        return (char)sym;
    }
    return '\0';
}

static bool handle_editor_event(const SDL_Event *e,
                                XbRdpProfileEditor *editor,
                                bool *save_requested,
                                bool *cancel_requested)
{
    if (e == NULL ||
        editor == NULL ||
        save_requested == NULL ||
        cancel_requested == NULL) {
        return false;
    }

    if (e->type == SDL_KEYDOWN && e->key.repeat == 0) {
        SDL_Scancode scancode = e->key.keysym.scancode;
        char text;

        if (scancode == SDL_SCANCODE_UP) {
            profile_editor_move_field(editor, -1);
            return true;
        }
        if (scancode == SDL_SCANCODE_TAB &&
            (e->key.keysym.mod & KMOD_SHIFT) != 0) {
            profile_editor_move_field(editor, -1);
            return true;
        }
        if (scancode == SDL_SCANCODE_DOWN ||
            scancode == SDL_SCANCODE_TAB ||
            scancode == SDL_SCANCODE_RETURN ||
            scancode == SDL_SCANCODE_KP_ENTER) {
            profile_editor_move_field(editor, 1);
            return true;
        }
        if (scancode == SDL_SCANCODE_HOME) {
            profile_editor_set_field(editor, 0);
            return true;
        }
        if (scancode == SDL_SCANCODE_END) {
            profile_editor_set_field(editor, XBRDP_EDIT_FIELD_COUNT - 1);
            return true;
        }
        if (scancode == SDL_SCANCODE_ESCAPE) {
            *cancel_requested = true;
            return true;
        }
        if (scancode == SDL_SCANCODE_F5) {
            *save_requested = true;
            return true;
        }
        if (scancode == SDL_SCANCODE_BACKSPACE) {
            profile_editor_backspace(editor);
            return true;
        }
        if (scancode == SDL_SCANCODE_DELETE) {
            profile_editor_clear_field(editor);
            return true;
        }

        text = sdl_key_to_text_char(&e->key.keysym);
        if (text != '\0') {
            char buffer[2] = { text, '\0' };
            profile_editor_append_text(editor, buffer);
            return true;
        }
    }

    if (e->type == SDL_MOUSEBUTTONDOWN &&
        e->button.button == SDL_BUTTON_LEFT) {
        if (local_button_hit(e->button.x, e->button.y, 72, 400, 148, 24)) {
            *save_requested = true;
            return true;
        }
        if (local_button_hit(e->button.x, e->button.y, 232, 400, 148, 24)) {
            *cancel_requested = true;
            return true;
        }
    }

    return false;
}

static const char *session_state_name(const XbRdpTlsMcsResult *tls_mcs, bool tls_attempted)
{
    if (!tls_attempted) {
        return "probe";
    }
    if (tls_mcs == NULL) {
        return "none";
    }
    if (tls_mcs->status == XBRDP_TLS_OK && tls_mcs->update_pdu_count > 0) {
        return "live";
    }
    return XbRdpTlsStatus_Name(tls_mcs->status);
}

static const char *probe_failure_brief(XbRdpProbeStatus status)
{
    switch (status) {
        case XBRDP_PROBE_OK:
            return "ok";
        case XBRDP_PROBE_CONNECT_FAILED:
            return "tcp connect";
        case XBRDP_PROBE_SEND_FAILED:
            return "probe send";
        case XBRDP_PROBE_RECV_FAILED:
            return "probe recv";
        case XBRDP_PROBE_BAD_TPKT:
            return "bad TPKT";
        case XBRDP_PROBE_BAD_X224:
            return "bad X224";
        case XBRDP_PROBE_NEGOTIATION_FAILURE:
            return "server refused protocol";
        case XBRDP_PROBE_NO_NEGOTIATION_DATA:
            return "no negotiation data";
        default:
            return "unknown probe";
    }
}

static void format_connect_failure(const XbRdpProbeResult *probe,
                                   const XbRdpTlsMcsResult *tls_mcs,
                                   bool tls_attempted,
                                   char *message,
                                   size_t message_size)
{
    if (message == NULL || message_size == 0) {
        return;
    }

    if (probe == NULL) {
        snprintf(message, message_size, "Connect failed: no probe result");
        return;
    }

    if (probe->status != XBRDP_PROBE_OK) {
        if (probe->status == XBRDP_PROBE_NEGOTIATION_FAILURE) {
            snprintf(message,
                     message_size,
                     "Probe failed: %s 0x%08lx",
                     probe_failure_brief(probe->status),
                     (unsigned long)probe->failure_code);
        } else if (probe->socket_error != 0) {
            snprintf(message,
                     message_size,
                     "Probe failed: %s sock %d",
                     probe_failure_brief(probe->status),
                     probe->socket_error);
        } else {
            snprintf(message,
                     message_size,
                     "Probe failed: %s",
                     probe_failure_brief(probe->status));
        }
        return;
    }

    if (probe->selected_protocol != XBRDP_PROTOCOL_SSL) {
        snprintf(message,
                 message_size,
                 "Server selected %s; TLS required",
                 XbRdpProtocol_Name(probe->selected_protocol));
        return;
    }

    if (!tls_attempted || tls_mcs == NULL) {
        snprintf(message, message_size, "Connect failed before TLS");
        return;
    }

    switch (tls_mcs->status) {
        case XBRDP_TLS_OK:
            snprintf(message, message_size, "Connect failed: no session");
            break;
        case XBRDP_TLS_CONNECT_FAILED:
            snprintf(message,
                     message_size,
                     "RDP failed: tcp connect sock %d",
                     tls_mcs->socket_error);
            break;
        case XBRDP_TLS_NEGOTIATION_FAILED:
            snprintf(message,
                     message_size,
                     "RDP failed: negotiate %s",
                     probe_failure_brief(tls_mcs->negotiation.status));
            break;
        case XBRDP_TLS_ATTACH_FAILED:
            snprintf(message,
                     message_size,
                     "RDP failed: attach %s",
                     XbRdpMcsStatus_Name(tls_mcs->attach.status));
            break;
        case XBRDP_TLS_CHANNEL_JOIN_FAILED:
            snprintf(message,
                     message_size,
                     "RDP failed: channel join %u",
                     tls_mcs->join_count);
            break;
        case XBRDP_TLS_CLIENT_INFO_FAILED:
            snprintf(message, message_size, "RDP failed: client info");
            break;
        case XBRDP_TLS_ACTIVATION_FAILED:
            snprintf(message,
                     message_size,
                     "RDP failed: activation rsp %d",
                     tls_mcs->activation_response_count);
            break;
        case XBRDP_TLS_SERVER_RESPONSE_FAILED:
            snprintf(message,
                     message_size,
                     "RDP failed: server response %dB",
                     tls_mcs->server_response_len);
            break;
        case XBRDP_TLS_WRITE_FAILED:
            snprintf(message,
                     message_size,
                     "RDP failed: write tls %d sock %d",
                     tls_mcs->tls_error,
                     tls_mcs->socket_error);
            break;
        case XBRDP_TLS_READ_FAILED:
            snprintf(message,
                     message_size,
                     "RDP failed: read tls %d sock %d",
                     tls_mcs->tls_error,
                     tls_mcs->socket_error);
            break;
        default:
            snprintf(message,
                     message_size,
                     "RDP failed: %s",
                     XbRdpTlsStatus_Name(tls_mcs->status));
            break;
    }
}

static void format_session_disconnect(XbRdpTlsStatus read_status,
                                      const XbRdpTlsMcsResult *tls_mcs,
                                      char *message,
                                      size_t message_size)
{
    if (message == NULL || message_size == 0) {
        return;
    }

    if (tls_mcs != NULL &&
        (read_status == XBRDP_TLS_READ_FAILED ||
         read_status == XBRDP_TLS_WRITE_FAILED)) {
        snprintf(message,
                 message_size,
                 "Disconnected: %s tls %d sock %d",
                 XbRdpTlsStatus_Name(read_status),
                 tls_mcs->tls_error,
                 tls_mcs->socket_error);
    } else {
        snprintf(message,
                 message_size,
                 "Disconnected: %s",
                 XbRdpTlsStatus_Name(read_status));
    }
}

static uint32_t status_base_color(XbRdpProbeStatus status)
{
    switch (status) {
        case XBRDP_PROBE_OK:
            return 0x00284a34u;
        case XBRDP_PROBE_NEGOTIATION_FAILURE:
        case XBRDP_PROBE_NO_NEGOTIATION_DATA:
            return 0x00493f24u;
        case XBRDP_PROBE_CONNECT_FAILED:
            return 0x00442124u;
        default:
            return 0x001b3045u;
    }
}

static void texture_fill_rect(uint32_t *pixels,
                              int pitch_pixels,
                              int texture_width,
                              int texture_height,
                              int x,
                              int y,
                              int width,
                              int height,
                              uint32_t color)
{
    if (pixels == NULL || pitch_pixels <= 0 || width <= 0 || height <= 0) {
        return;
    }

    if (x < 0) {
        width += x;
        x = 0;
    }
    if (y < 0) {
        height += y;
        y = 0;
    }
    if (x + width > texture_width) {
        width = texture_width - x;
    }
    if (y + height > texture_height) {
        height = texture_height - y;
    }
    if (width <= 0 || height <= 0) {
        return;
    }

    for (int yy = 0; yy < height; ++yy) {
        uint32_t *row = pixels + (y + yy) * pitch_pixels + x;
        for (int xx = 0; xx < width; ++xx) {
            row[xx] = color;
        }
    }
}

static void texture_draw_char(uint32_t *pixels,
                              int pitch_pixels,
                              int texture_width,
                              int texture_height,
                              int x,
                              int y,
                              char ch,
                              int scale,
                              uint32_t color)
{
    unsigned char c = (unsigned char)ch;
    const unsigned char *glyph;

    if (pixels == NULL || pitch_pixels <= 0 || scale <= 0) {
        return;
    }

    if (c > 127) {
        c = '?';
    }
    glyph = overlay_font + c * FONT_HEIGHT;

    for (int row = 0; row < FONT_HEIGHT; ++row) {
        unsigned char bits = glyph[row];
        for (int col = 0; col < FONT_WIDTH; ++col) {
            if ((bits & (0x80u >> col)) == 0) {
                continue;
            }
            texture_fill_rect(pixels,
                              pitch_pixels,
                              texture_width,
                              texture_height,
                              x + col * scale,
                              y + row * scale,
                              scale,
                              scale,
                              color);
        }
    }
}

static void texture_draw_text(uint32_t *pixels,
                              int pitch_pixels,
                              int texture_width,
                              int texture_height,
                              int x,
                              int y,
                              const char *text,
                              int scale,
                              uint32_t color)
{
    int start_x = x;

    while (text != NULL && *text != '\0') {
        if (*text == '\n') {
            y += (FONT_HEIGHT + 2) * scale;
            x = start_x;
        } else {
            texture_draw_char(pixels,
                              pitch_pixels,
                              texture_width,
                              texture_height,
                              x,
                              y,
                              *text,
                              scale,
                              color);
            x += (FONT_WIDTH + 1) * scale;
        }
        ++text;
    }
}

static void fill_planning_texture(SDL_Texture *texture,
                                  int width,
                                  int height,
                                  unsigned int frame,
                                  XbRdpProbeStatus status,
                                  XbRdpAppState app_state,
                                  const XbRdpConnectionProfile *profiles,
                                  int profile_count,
                                  int selected_profile,
                                  const XbRdpProfileEditor *editor,
                                  const char *menu_message,
                                  int net_status,
                                  const XbRdpTlsMcsResult *tls_mcs,
                                  bool tls_attempted,
                                  const XbRdpUsbInputState *usb_input)
{
    void *pixels = NULL;
    int pitch = 0;
    XbRdpProbeStatus color_status =
        app_state == XBRDP_APP_DISCONNECTED ? status : XBRDP_PROBE_OK;
    uint32_t base = status_base_color(color_status);
    char line[128];
    char network_line[128];
    char video_line[128];
    const XbRdpConnectionProfile *profile = NULL;
    int pitch_pixels;
    int progress_x;

    if (profiles != NULL && profile_count > 0) {
        if (selected_profile < 0 || selected_profile >= profile_count) {
            selected_profile = 0;
        }
        profile = &profiles[selected_profile];
    }
    if (app_state == XBRDP_APP_PROFILE_EDIT && editor != NULL) {
        profile = &editor->draft;
    }

    if (SDL_LockTexture(texture, NULL, &pixels, &pitch) != 0) {
        return;
    }

    pitch_pixels = pitch / (int)sizeof(uint32_t);
    for (int y = 0; y < height; ++y) {
        uint32_t *row = (uint32_t *)((char *)pixels + y * pitch);
        for (int x = 0; x < width; ++x) {
            unsigned int grid = (((x / 32) ^ (y / 32)) & 1) ? 8 : 0;
            unsigned int shade = (unsigned int)((x + y) / 18);
            unsigned int r = ((base >> 16) & 255u) + grid + (shade / 5);
            unsigned int g = ((base >> 8) & 255u) + grid + (shade / 4);
            unsigned int b = (base & 255u) + grid + (shade / 3);
            row[x] = 0xFF000000u | ((r & 255u) << 16) | ((g & 255u) << 8) | (b & 255u);
        }
    }

    if (app_state == XBRDP_APP_CONNECTING) {
        int panel_x = XBRDP_CONNECT_PANEL_X;
        int panel_y = XBRDP_CONNECT_PANEL_Y;
        int panel_w = width - panel_x * 2;
        int panel_h = height - 88;

        texture_fill_rect((uint32_t *)pixels, pitch_pixels, width, height,
                          panel_x, panel_y, panel_w, panel_h, 0xFF070b0eu);
        texture_fill_rect((uint32_t *)pixels, pitch_pixels, width, height,
                          panel_x, panel_y, panel_w, 3, 0xFF84c98au);
        texture_fill_rect((uint32_t *)pixels, pitch_pixels, width, height,
                          panel_x, panel_y + panel_h - 3, panel_w, 3, 0xFF1b2932u);

        texture_draw_text((uint32_t *)pixels, pitch_pixels, width, height,
                          48, 42, "Connection log", 2, 0xFFf4f7f2u);
        texture_draw_text((uint32_t *)pixels, pitch_pixels, width, height,
                          50, 76,
                          menu_message != NULL && menu_message[0] != '\0' ?
                              menu_message : "Connecting to Remote Desktop",
                          1, 0xFFb7c8bdu);

        snprintf(line, sizeof(line), "Profile   %s",
                 profile != NULL ? profile->name : "Default");
        texture_draw_text((uint32_t *)pixels, pitch_pixels, width, height,
                          48, 100, line, 1, 0xFFf4f7f2u);
        snprintf(line, sizeof(line), "Server    %s:%d",
                 profile != NULL ? profile->host : XBRDP_SERVER_HOST,
                 profile != NULL ? profile->port : XBRDP_SERVER_PORT);
        texture_draw_text((uint32_t *)pixels, pitch_pixels, width, height,
                          48, 122, line, 1, 0xFFf4f7f2u);

        texture_fill_rect((uint32_t *)pixels, pitch_pixels, width, height,
                          48, 144, width - 96, 2, 0xFF26313au);
        texture_fill_rect((uint32_t *)pixels, pitch_pixels, width, height,
                          48, height - 56, width - 96, 6, 0xFF26313au);
        progress_x = 48 + (int)((frame * 17u) % (unsigned int)(width - 128));
        texture_fill_rect((uint32_t *)pixels, pitch_pixels, width, height,
                          progress_x, height - 56, 32, 6, 0xFF84c98au);
        texture_draw_text((uint32_t *)pixels, pitch_pixels, width, height,
                          48, height - 32, "Handshake in progress", 1, 0xFFb7c8bdu);

        if (width == g_fb_width && height == g_fb_height) {
            for (int y = 0; y < height; ++y) {
                const uint32_t *src = (const uint32_t *)((const char *)pixels + y * pitch);
                uint32_t *dst = rdp_framebuffer + y * g_fb_width;
                for (int x = 0; x < width; ++x) {
                    dst[x] = src[x] & 0x00ffffffu;
                }
            }
        }

        SDL_UnlockTexture(texture);
        return;
    }

    texture_fill_rect((uint32_t *)pixels, pitch_pixels, width, height,
                      32, 34, width - 64, 92, 0xFF111820u);
    texture_fill_rect((uint32_t *)pixels, pitch_pixels, width, height,
                      32, 126, width - 64, 2, 0xFF5aa06au);
    texture_draw_text((uint32_t *)pixels, pitch_pixels, width, height,
                      48, 50, "OGXB RDP", 2, 0xFFf4f7f2u);
    texture_draw_text((uint32_t *)pixels, pitch_pixels, width, height,
                      50, 92,
                      app_state == XBRDP_APP_PROFILE_MENU ?
                          "Select a Remote Desktop profile" :
                      app_state == XBRDP_APP_PROFILE_EDIT ?
                          "Edit Remote Desktop profile" :
                      app_state == XBRDP_APP_HELP ?
                          "Controls, storage, and build details" :
                          "Original Xbox Remote Desktop",
                      1, 0xFFb7c8bdu);
    snprintf(line,
             sizeof(line),
             "build %s default",
             XBRDP_BUILD_REV);
    texture_draw_text((uint32_t *)pixels, pitch_pixels, width, height,
                      width - 190, 56, line, 1, 0xFF82928bu);

    snprintf(video_line,
             sizeof(video_line),
             "VID %s L%dx%d Q%dx%d R%dx%d %s AV%d%d%d",
             video_profile_name(),
             g_display_width,
             g_display_height,
             g_display_requested_width,
             g_display_requested_height,
             g_fb_width,
             g_fb_height,
             menu_present_path_name(),
             g_video_diag.allow_480p ? 1 : 0,
             g_video_diag.allow_720p ? 1 : 0,
             g_video_diag.allow_1080i ? 1 : 0);
    texture_draw_text((uint32_t *)pixels, pitch_pixels, width, height,
                      48, 136, video_line, 1, 0xFF9fb0a7u);
    snprintf(line, sizeof(line), "F7 video  F8 %s copy", render_copy_mode_name());
    texture_draw_text((uint32_t *)pixels, pitch_pixels, width, height,
                      48, 148, line, 1, 0xFF9fb0a7u);

    texture_fill_rect((uint32_t *)pixels, pitch_pixels, width, height,
                      48, 160, width - 96, 272, 0xFF10161cu);
    texture_fill_rect((uint32_t *)pixels, pitch_pixels, width, height,
                      48, 160, 8, 272,
                      color_status == XBRDP_PROBE_OK ? 0xFF5aa06au : 0xFFb58a4au);

#if XBRDP_NET_USE_STATIC
    snprintf(network_line, sizeof(network_line), "Network   %d static  %s", net_status,
             ip4addr_ntoa(netif_ip4_addr(g_pnetif)));
#else
    snprintf(network_line, sizeof(network_line), "Network   %d dhcp    %s", net_status,
             ip4addr_ntoa(netif_ip4_addr(g_pnetif)));
#endif
    if (app_state == XBRDP_APP_HELP) {
        texture_draw_text((uint32_t *)pixels, pitch_pixels, width, height,
                          72, 184, "Controls", 1, 0xFFf4f7f2u);
        texture_draw_text((uint32_t *)pixels, pitch_pixels, width, height,
                          88, 212, "Enter/A or click Connect starts the selected profile", 1, 0xFFc7d5ceu);
        texture_draw_text((uint32_t *)pixels, pitch_pixels, width, height,
                          88, 236, "F2/X edit  F3/Start+X new  Del/Black delete", 1, 0xFFc7d5ceu);
        texture_draw_text((uint32_t *)pixels, pitch_pixels, width, height,
                          88, 260, "F5 save profiles  F6 reload profiles", 1, 0xFFc7d5ceu);
        texture_draw_text((uint32_t *)pixels, pitch_pixels, width, height,
                          88, 284, "F7 video mode  F8 render mode  F9/F10 mouse speed", 1, 0xFFc7d5ceu);
        texture_draw_text((uint32_t *)pixels, pitch_pixels, width, height,
                          88, 308, "Y cycles controller pointer speed", 1, 0xFFc7d5ceu);
        texture_draw_text((uint32_t *)pixels, pitch_pixels, width, height,
                          72, 332, "Files", 1, 0xFFf4f7f2u);
        texture_draw_text((uint32_t *)pixels, pitch_pixels, width, height,
                          88, 360, "Profiles save to E:\\xbrdp_profiles.ini", 1, 0xFFc7d5ceu);
        texture_draw_text((uint32_t *)pixels, pitch_pixels, width, height,
                          88, 384, "Fallback profile file can live beside the XBE on D:", 1, 0xFFc7d5ceu);
    } else if (app_state == XBRDP_APP_PROFILE_MENU) {
        int first_profile = selected_profile - 1;
        if (first_profile < 0) {
            first_profile = 0;
        }
        if (first_profile + 3 > profile_count) {
            first_profile = profile_count - 3;
        }
        if (first_profile < 0) {
            first_profile = 0;
        }

        snprintf(line, sizeof(line), "Profiles  %d/%d",
                 selected_profile + 1,
                 profile_count);
        texture_draw_text((uint32_t *)pixels, pitch_pixels, width, height,
                          72, 184, line, 1, 0xFFf4f7f2u);

        for (int i = 0; i < 3 && first_profile + i < profile_count; ++i) {
            int index = first_profile + i;
            int row_y = 208 + i * 24;
            uint32_t text_color = 0xFFc7d5ceu;
            if (index == selected_profile) {
                texture_fill_rect((uint32_t *)pixels, pitch_pixels, width, height,
                                  72, row_y - 2, width - 144, 22, 0xFF1b2932u);
                texture_fill_rect((uint32_t *)pixels, pitch_pixels, width, height,
                                  72, row_y - 2, 4, 22, 0xFF84c98au);
                text_color = 0xFFf4f7f2u;
            }
            snprintf(line, sizeof(line), "%c %-24s %s:%d",
                     index == selected_profile ? '>' : ' ',
                     profiles[index].name,
                     profiles[index].host,
                     profiles[index].port);
            texture_draw_text((uint32_t *)pixels, pitch_pixels, width, height,
                              88, row_y, line, 1, text_color);
        }

        if (profile_count == 0) {
            texture_draw_text((uint32_t *)pixels, pitch_pixels, width, height,
                              88, 208, "No profiles found", 1, 0xFFf4f7f2u);
        }
    } else if (app_state == XBRDP_APP_PROFILE_EDIT && editor != NULL) {
        char value[96];
        snprintf(line, sizeof(line), "%s profile",
                 editor->creating ? "New" : "Edit");
        texture_draw_text((uint32_t *)pixels, pitch_pixels, width, height,
                          72, 184, line, 1, 0xFFf4f7f2u);

        for (int i = 0; i < XBRDP_EDIT_FIELD_COUNT; ++i) {
            int row_y = 208 + i * 24;
            uint32_t text_color = 0xFFc7d5ceu;
            if (i == editor->field) {
                texture_fill_rect((uint32_t *)pixels,
                                  pitch_pixels,
                                  width,
                                  height,
                                  72,
                                  row_y - 2,
                                  width - 144,
                                  22,
                                  0xFF1b2932u);
                texture_fill_rect((uint32_t *)pixels,
                                  pitch_pixels,
                                  width,
                                  height,
                                  72,
                                  row_y - 2,
                                  4,
                                  22,
                                  0xFF84c98au);
                text_color = 0xFFf4f7f2u;
            }
            profile_editor_field_value(editor, i, value, sizeof(value));
            snprintf(line, sizeof(line), "%c %-10s %s",
                     i == editor->field ? '>' : ' ',
                     profile_edit_field_name(i),
                     value);
            texture_draw_text((uint32_t *)pixels,
                              pitch_pixels,
                              width,
                              height,
                              88,
                              row_y,
                              line,
                              1,
                              text_color);
        }
    } else {
        snprintf(line, sizeof(line), "State     %s", app_state_name(app_state));
        texture_draw_text((uint32_t *)pixels, pitch_pixels, width, height,
                          72, 184, line, 1, 0xFFf4f7f2u);
        texture_fill_rect((uint32_t *)pixels, pitch_pixels, width, height,
                          72, 208, width - 144, 28, 0xFF1b2932u);
        texture_fill_rect((uint32_t *)pixels, pitch_pixels, width, height,
                          72, 208, 4, 28, 0xFF84c98au);
        snprintf(line, sizeof(line), "Profile   %s",
                 profile != NULL ? profile->name : "Default");
        texture_draw_text((uint32_t *)pixels, pitch_pixels, width, height,
                          88, 214, line, 1, 0xFFf4f7f2u);
    }

    if (app_state != XBRDP_APP_PROFILE_EDIT && app_state != XBRDP_APP_HELP) {
        snprintf(line, sizeof(line), "Server    %s:%d",
                 profile != NULL ? profile->host : XBRDP_SERVER_HOST,
                 profile != NULL ? profile->port : XBRDP_SERVER_PORT);
        texture_draw_text((uint32_t *)pixels, pitch_pixels, width, height,
                          72, 280, line, 1, 0xFFf4f7f2u);

        snprintf(line, sizeof(line), "User      %s%s%s",
                 profile != NULL && profile->domain[0] != '\0' ? profile->domain : "",
                 profile != NULL && profile->domain[0] != '\0' ? "\\" : "",
                 profile != NULL ? profile->username : XBRDP_USERNAME);
        texture_draw_text((uint32_t *)pixels, pitch_pixels, width, height,
                          72, 304, line, 1, 0xFFf4f7f2u);

        texture_draw_text((uint32_t *)pixels, pitch_pixels, width, height,
                          72, 328, network_line, 1, 0xFFf4f7f2u);

        snprintf(line, sizeof(line), "Session   %s", session_state_name(tls_mcs, tls_attempted));
        texture_draw_text((uint32_t *)pixels, pitch_pixels, width, height,
                          72, 352, line, 1, 0xFFf4f7f2u);

        if (menu_message != NULL && menu_message[0] != '\0') {
            snprintf(line, sizeof(line), "Status    %.72s", menu_message);
        } else if (app_state == XBRDP_APP_DISCONNECTED) {
            snprintf(line, sizeof(line), "Status    disconnected");
        } else {
            snprintf(line, sizeof(line), "Input     keyboard %d  mouse %d  pad %d/%d",
                     XbRdpUsbInput_KeyboardCount(usb_input),
                     XbRdpUsbInput_MouseCount(usb_input),
                     XbRdpUsbInput_ControllerCount(usb_input),
                     XbRdpUsbInput_ControllerSpeedPercent(usb_input));
        }
        texture_draw_text((uint32_t *)pixels, pitch_pixels, width, height,
                          72, 376, line, 1, 0xFFf4f7f2u);
    }

    if (app_state == XBRDP_APP_CONNECTING) {
        texture_fill_rect((uint32_t *)pixels, pitch_pixels, width, height,
                          72, 400, width - 144, 6, 0xFF26313au);
        progress_x = 72 + (int)((frame * 17u) % (unsigned int)(width - 176));
        texture_fill_rect((uint32_t *)pixels, pitch_pixels, width, height,
                          progress_x, 400, 32, 6, 0xFF84c98au);
    } else if (app_state == XBRDP_APP_HELP) {
        texture_fill_rect((uint32_t *)pixels, pitch_pixels, width, height,
                          72, 400, 148, 24, 0xFF294238u);
        texture_draw_text((uint32_t *)pixels, pitch_pixels, width, height,
                          100, 405, "Back", 1, 0xFFf4f7f2u);
    } else if (app_state == XBRDP_APP_PROFILE_EDIT) {
        texture_fill_rect((uint32_t *)pixels, pitch_pixels, width, height,
                          72, 400, 148, 24, 0xFF294238u);
        texture_draw_text((uint32_t *)pixels, pitch_pixels, width, height,
                          100, 405, "Save", 1, 0xFFf4f7f2u);
        texture_fill_rect((uint32_t *)pixels, pitch_pixels, width, height,
                          232, 400, 148, 24, 0xFF202830u);
        texture_draw_text((uint32_t *)pixels, pitch_pixels, width, height,
                          260, 405, "Cancel", 1, 0xFF82928bu);
    } else {
        texture_fill_rect((uint32_t *)pixels, pitch_pixels, width, height,
                          72, 400, 148, 24, 0xFF294238u);
        texture_draw_text((uint32_t *)pixels, pitch_pixels, width, height,
                          92, 405, "Connect", 1, 0xFFf4f7f2u);
        texture_fill_rect((uint32_t *)pixels, pitch_pixels, width, height,
                          232, 400, 148, 24, 0xFF202830u);
        texture_draw_text((uint32_t *)pixels, pitch_pixels, width, height,
                          284, 405, "Edit", 1, 0xFFf4f7f2u);
        texture_fill_rect((uint32_t *)pixels, pitch_pixels, width, height,
                          392, 400, 148, 24, 0xFF202830u);
        texture_draw_text((uint32_t *)pixels, pitch_pixels, width, height,
                          444, 405, "Help", 1, 0xFFf4f7f2u);
    }

    if (app_state == XBRDP_APP_PROFILE_MENU) {
        texture_draw_text((uint32_t *)pixels, pitch_pixels, width, height,
                          48, height - 32, "F7 video  F8 render  F1 help  F2 edit  F3 new", 1, 0xFFb7c8bdu);
    } else if (app_state == XBRDP_APP_PROFILE_EDIT) {
        texture_draw_text((uint32_t *)pixels, pitch_pixels, width, height,
                          48, height - 32, "Type edit  Tab/S+Tab field  Home/End jump  F5 save", 1, 0xFFb7c8bdu);
    } else if (app_state == XBRDP_APP_HELP) {
        texture_draw_text((uint32_t *)pixels, pitch_pixels, width, height,
                          48, height - 32, "Esc/B/Right-click returns to profiles", 1, 0xFFb7c8bdu);
    } else if (app_state == XBRDP_APP_DISCONNECTED) {
        texture_draw_text((uint32_t *)pixels, pitch_pixels, width, height,
                          48, height - 32, "Enter/A reconnects; Esc/B returns to menu", 1, 0xFFb7c8bdu);
    } else if (app_state == XBRDP_APP_CONNECTING) {
        texture_draw_text((uint32_t *)pixels, pitch_pixels, width, height,
                          48, height - 32, "Connecting...", 1, 0xFFb7c8bdu);
    } else {
        texture_draw_text((uint32_t *)pixels, pitch_pixels, width, height,
                          48, height - 32, "Waiting for desktop updates", 1, 0xFFb7c8bdu);
    }

    if (width == g_fb_width && height == g_fb_height) {
        for (int y = 0; y < height; ++y) {
            const uint32_t *src = (const uint32_t *)((const char *)pixels + y * pitch);
            uint32_t *dst = rdp_framebuffer + y * g_fb_width;
            for (int x = 0; x < width; ++x) {
                dst[x] = src[x] & 0x00ffffffu;
            }
        }
    }

    SDL_UnlockTexture(texture);
}

static void render_local_shell_now(SDL_Renderer *renderer,
                                   SDL_Texture *texture,
                                   unsigned int frame,
                                   XbRdpProbeStatus status,
                                   XbRdpAppState app_state,
                                   const XbRdpConnectionProfile *profiles,
                                   int profile_count,
                                   int selected_profile,
                                   const XbRdpProfileEditor *editor,
                                   const char *menu_message,
                                   int net_status,
                                   const XbRdpTlsMcsResult *tls_mcs,
                                   bool tls_attempted,
                                   const XbRdpUsbInputState *usb_input)
{
    SDL_Rect dst = { 0, 0, g_display_width, g_display_height };

    if (renderer == NULL || texture == NULL) {
        return;
    }

    fill_planning_texture(texture,
                          g_fb_width,
                          g_fb_height,
                          frame,
                          status,
                          app_state,
                          profiles,
                          profile_count,
                          selected_profile,
                          editor,
                          menu_message,
                          net_status,
                          tls_mcs,
                          tls_attempted,
                          usb_input);
    SDL_RenderClear(renderer);
    SDL_RenderCopy(renderer, texture, NULL, &dst);
    SDL_RenderPresent(renderer);
}

static bool upload_framebuffer_texture(SDL_Texture *texture,
                                       const XbRdpDirtyRect *rect,
                                       bool full_upload,
                                       XbRdpPerfStats *perf)
{
    if (texture == NULL) {
        return false;
    }

    if (!full_upload && rect != NULL && rect->valid) {
        SDL_Rect src_rect = {
            rect->left,
            rect->top,
            rect->right - rect->left + 1,
            rect->bottom - rect->top + 1
        };
        const uint32_t *pixels = rdp_framebuffer +
                                 rect->top * g_fb_width +
                                 rect->left;
        unsigned int upload_start = SDL_GetTicks();
        SDL_UpdateTexture(texture,
                          &src_rect,
                          pixels,
                          g_fb_width * (int)sizeof(uint32_t));
        perf_stats_note_texture_upload(perf,
                                       false,
                                       src_rect.w,
                                       src_rect.h,
                                       SDL_GetTicks() - upload_start);
        return true;
    }

    unsigned int upload_start = SDL_GetTicks();
    SDL_UpdateTexture(texture,
                      NULL,
                      rdp_framebuffer,
                      g_fb_width * (int)sizeof(uint32_t));
    perf_stats_note_texture_upload(perf,
                                   true,
                                   g_fb_width,
                                   g_fb_height,
                                   SDL_GetTicks() - upload_start);
    return true;
}

static uint32_t overlay_blend_pixel(uint32_t dst, uint32_t src, uint8_t alpha)
{
    uint32_t inv = 255u - alpha;
    uint32_t sr = (src >> 16) & 0xffu;
    uint32_t sg = (src >> 8) & 0xffu;
    uint32_t sb = src & 0xffu;
    uint32_t dr = (dst >> 16) & 0xffu;
    uint32_t dg = (dst >> 8) & 0xffu;
    uint32_t db = dst & 0xffu;

    dr = (sr * alpha + dr * inv + 127u) / 255u;
    dg = (sg * alpha + dg * inv + 127u) / 255u;
    db = (sb * alpha + db * inv + 127u) / 255u;
    return (dr << 16) | (dg << 8) | db;
}

static void overlay_fill_rect(XbRdpOverlayTarget *target,
                              int x,
                              int y,
                              int width,
                              int height,
                              uint32_t color,
                              uint8_t alpha)
{
    if (target == NULL || width <= 0 || height <= 0) {
        return;
    }

    if (!target->direct) {
        SDL_Rect rect = { x, y, width, height };
        SDL_SetRenderDrawBlendMode(target->renderer, SDL_BLENDMODE_BLEND);
        SDL_SetRenderDrawColor(target->renderer,
                               (uint8_t)(color >> 16),
                               (uint8_t)(color >> 8),
                               (uint8_t)color,
                               alpha);
        SDL_RenderFillRect(target->renderer, &rect);
        return;
    }

    if (target->framebuffer == NULL || target->pitch_pixels <= 0) {
        return;
    }

    if (x < 0) {
        width += x;
        x = 0;
    }
    if (y < 0) {
        height += y;
        y = 0;
    }
    if (x + width > g_fb_width) {
        width = g_fb_width - x;
    }
    if (y + height > g_fb_height) {
        height = g_fb_height - y;
    }
    if (width <= 0 || height <= 0) {
        return;
    }

    for (int yy = 0; yy < height; ++yy) {
        uint32_t *dst = target->framebuffer + (y + yy) * target->pitch_pixels + x;
        if (alpha == 255) {
            for (int xx = 0; xx < width; ++xx) {
                dst[xx] = color;
            }
        } else {
            for (int xx = 0; xx < width; ++xx) {
                dst[xx] = overlay_blend_pixel(dst[xx], color, alpha);
            }
        }
    }
}

static void overlay_draw_char(XbRdpOverlayTarget *target,
                              int x,
                              int y,
                              char ch,
                              int scale,
                              uint32_t color)
{
    unsigned char c = (unsigned char)ch;
    const unsigned char *glyph = overlay_font + c * FONT_HEIGHT;

    if (c > 127) {
        c = '?';
        glyph = overlay_font + c * FONT_HEIGHT;
    }

    if (target != NULL && target->direct && target->framebuffer != NULL && scale == 1) {
        for (int row = 0; row < FONT_HEIGHT; ++row) {
            int dst_y = y + row;
            unsigned char bits = glyph[row];
            if (dst_y < 0 || dst_y >= g_fb_height) {
                continue;
            }
            for (int col = 0; col < FONT_WIDTH; ++col) {
                int dst_x = x + col;
                if (dst_x < 0 || dst_x >= g_fb_width) {
                    continue;
                }
                if ((bits & (0x80u >> col)) != 0) {
                    target->framebuffer[dst_y * target->pitch_pixels + dst_x] = color;
                }
            }
        }
        return;
    }

    for (int row = 0; row < FONT_HEIGHT; ++row) {
        unsigned char bits = glyph[row];
        for (int col = 0; col < FONT_WIDTH; ++col) {
            if ((bits & (0x80u >> col)) != 0) {
                overlay_fill_rect(target,
                                  x + col * scale,
                                  y + row * scale,
                                  scale,
                                  scale,
                                  color,
                                  255);
            }
        }
    }
}

static void overlay_draw_text(XbRdpOverlayTarget *target,
                              int x,
                              int y,
                              const char *text,
                              int scale,
                              uint32_t color)
{
    int start_x = x;

    while (text != NULL && *text != '\0') {
        if (*text == '\n') {
            y += (FONT_HEIGHT + 2) * scale;
            x = start_x;
        } else {
            overlay_draw_char(target, x, y, *text, scale, color);
            x += (FONT_WIDTH + 1) * scale;
        }
        ++text;
    }
}

static void draw_cursor_line(SDL_Renderer *renderer,
                             int origin_x,
                             int origin_y,
                             const int *points,
                             int point_count,
                             int scale)
{
    for (int i = 0; i + 3 < point_count; i += 4) {
        SDL_RenderDrawLine(renderer,
                           origin_x + points[i] * scale,
                           origin_y + points[i + 1] * scale,
                           origin_x + points[i + 2] * scale,
                           origin_y + points[i + 3] * scale);
    }
}

static void draw_local_cursor(SDL_Renderer *renderer, int pointer_x, int pointer_y)
{
    static const int outline_lines[] = {
        0, 0, 0, 17,
        0, 0, 12, 12,
        0, 17, 4, 13,
        4, 13, 7, 20,
        7, 20, 10, 19,
        10, 19, 7, 12,
        7, 12, 12, 12
    };
    static const int fill_lines[] = {
        1, 3, 1, 14,
        2, 4, 2, 13,
        3, 5, 3, 12,
        4, 6, 4, 11,
        5, 7, 5, 12,
        6, 8, 6, 13,
        7, 9, 9, 11
    };
    int scale = 2;
    int draw_x = scale_coord(pointer_x, g_fb_width, g_display_width);
    int draw_y = scale_coord(pointer_y, g_fb_height, g_display_height);

    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
    draw_cursor_line(renderer,
                     draw_x + scale,
                     draw_y + scale,
                     outline_lines,
                     (int)(sizeof(outline_lines) / sizeof(outline_lines[0])),
                     scale);

    SDL_SetRenderDrawColor(renderer, 255, 255, 255, 255);
    draw_cursor_line(renderer,
                     draw_x,
                     draw_y,
                     outline_lines,
                     (int)(sizeof(outline_lines) / sizeof(outline_lines[0])),
                     scale);
    SDL_SetRenderDrawColor(renderer, 255, 255, 255, 210);
    draw_cursor_line(renderer,
                     draw_x,
                     draw_y,
                     fill_lines,
                     (int)(sizeof(fill_lines) / sizeof(fill_lines[0])),
                     scale);

    SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
    SDL_RenderDrawPoint(renderer, draw_x, draw_y);
}

static bool draw_server_cursor(SDL_Renderer *renderer,
                               const XbRdpPointerImage *cursor,
                               int pointer_x,
                               int pointer_y)
{
    int draw_x;
    int draw_y;

    if (cursor == NULL || !cursor->valid || !cursor->visible ||
        cursor->width == 0 || cursor->height == 0 ||
        cursor->width > XBRDP_POINTER_MAX_WIDTH ||
        cursor->height > XBRDP_POINTER_MAX_HEIGHT) {
        return false;
    }

    draw_x = scale_coord(pointer_x, g_fb_width, g_display_width) - cursor->hot_x;
    draw_y = scale_coord(pointer_y, g_fb_height, g_display_height) - cursor->hot_y;
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
    for (int y = 0; y < (int)cursor->height; ++y) {
        for (int x = 0; x < (int)cursor->width; ++x) {
            uint32_t pixel = cursor->pixels[y * XBRDP_POINTER_MAX_WIDTH + x];
            uint8_t a = (uint8_t)(pixel >> 24);
            if (a == 0) {
                continue;
            }
            SDL_SetRenderDrawColor(renderer,
                                   (uint8_t)(pixel >> 16),
                                   (uint8_t)(pixel >> 8),
                                   (uint8_t)pixel,
                                   a);
            SDL_RenderDrawPoint(renderer, draw_x + x, draw_y + y);
        }
    }
    return true;
}

static bool direct_present_supported(void)
{
    VIDEO_MODE vm = XVideoGetMode();
    return vm.bpp == 32 &&
           vm.width >= g_fb_width &&
           vm.height >= g_fb_height &&
           g_display_width == g_fb_width &&
           g_display_height == g_fb_height;
}

static void direct_copy_remote_rect_to_shadow(const XbRdpDirtyRect *rect)
{
    const uint32_t *src;
    uint32_t *dst;
    int width;

    if (rect == NULL || !rect->valid) {
        return;
    }

    width = rect->right - rect->left + 1;
    src = rdp_framebuffer + rect->top * g_fb_width + rect->left;
    dst = direct_framebuffer + rect->top * g_fb_width + rect->left;
    for (int y = rect->top; y <= rect->bottom; ++y) {
        memcpy(dst, src, (size_t)width * sizeof(uint32_t));
        src += g_fb_width;
        dst += g_fb_width;
    }
}

static void direct_copy_shadow_rect_to_video(uint32_t *dst_fb,
                                             int pitch_pixels,
                                             const XbRdpDirtyRect *rect)
{
    const uint32_t *src;
    uint32_t *dst;
    int width;

    if (rect == NULL || !rect->valid || dst_fb == NULL || pitch_pixels <= 0) {
        return;
    }

    width = rect->right - rect->left + 1;
    src = direct_framebuffer + rect->top * g_fb_width + rect->left;
    dst = dst_fb + rect->top * pitch_pixels + rect->left;
    for (int y = rect->top; y <= rect->bottom; ++y) {
        memcpy(dst, src, (size_t)width * sizeof(uint32_t));
        src += g_fb_width;
        dst += pitch_pixels;
    }
}

static void direct_copy_remote_rect_to_shadow_and_video(uint32_t *dst_fb,
                                                        int pitch_pixels,
                                                        const XbRdpDirtyRect *rect)
{
    const uint32_t *src;
    uint32_t *shadow_dst;
    uint32_t *video_dst;
    int width;

    if (rect == NULL || !rect->valid || dst_fb == NULL || pitch_pixels <= 0) {
        return;
    }

    width = rect->right - rect->left + 1;
    src = rdp_framebuffer + rect->top * g_fb_width + rect->left;
    shadow_dst = direct_framebuffer + rect->top * g_fb_width + rect->left;
    video_dst = dst_fb + rect->top * pitch_pixels + rect->left;
    for (int y = rect->top; y <= rect->bottom; ++y) {
        memcpy(shadow_dst, src, (size_t)width * sizeof(uint32_t));
        memcpy(video_dst, src, (size_t)width * sizeof(uint32_t));
        src += g_fb_width;
        shadow_dst += g_fb_width;
        video_dst += pitch_pixels;
    }
}

static void direct_copy_remote_rect_list_to_shadow(const XbRdpDirtyRectList *list)
{
    if (list == NULL || list->count <= 0) {
        return;
    }

    for (int i = 0; i < list->count; ++i) {
        direct_copy_remote_rect_to_shadow(&list->rects[i]);
    }
}

static void direct_copy_remote_rect_list_to_shadow_and_video(uint32_t *dst_fb,
                                                             int pitch_pixels,
                                                             const XbRdpDirtyRectList *list)
{
    if (list == NULL || list->count <= 0) {
        return;
    }

    for (int i = 0; i < list->count; ++i) {
        direct_copy_remote_rect_to_shadow_and_video(dst_fb,
                                                    pitch_pixels,
                                                    &list->rects[i]);
    }
}

static void direct_copy_shadow_rect_list_to_video(uint32_t *dst_fb,
                                                  int pitch_pixels,
                                                  const XbRdpDirtyRectList *list)
{
    if (list == NULL || list->count <= 0) {
        return;
    }

    for (int i = 0; i < list->count; ++i) {
        direct_copy_shadow_rect_to_video(dst_fb, pitch_pixels, &list->rects[i]);
    }
}

static void direct_put_pixel(uint32_t *dst_fb,
                             int pitch_pixels,
                             int x,
                             int y,
                             uint32_t color)
{
    if (x < 0 || y < 0 || x >= g_fb_width || y >= g_fb_height) {
        return;
    }
    dst_fb[y * pitch_pixels + x] = color;
}

static void direct_draw_line(uint32_t *dst_fb,
                             int pitch_pixels,
                             int x0,
                             int y0,
                             int x1,
                             int y1,
                             uint32_t color)
{
    int dx = x1 > x0 ? x1 - x0 : x0 - x1;
    int sx = x0 < x1 ? 1 : -1;
    int dy = y1 > y0 ? y0 - y1 : y1 - y0;
    int sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;

    while (true) {
        int e2;
        direct_put_pixel(dst_fb, pitch_pixels, x0, y0, color);
        if (x0 == x1 && y0 == y1) {
            break;
        }
        e2 = err * 2;
        if (e2 >= dy) {
            err += dy;
            x0 += sx;
        }
        if (e2 <= dx) {
            err += dx;
            y0 += sy;
        }
    }
}

static void direct_draw_local_cursor(uint32_t *dst_fb,
                                     int pitch_pixels,
                                     int pointer_x,
                                     int pointer_y,
                                     XbRdpDirectCursorState *state)
{
    int x = pointer_x;
    int y = pointer_y;
    uint32_t white = 0x00ffffffu;
    uint32_t black = 0x00000000u;

    direct_draw_line(dst_fb, pitch_pixels, x, y, x, y + 18, black);
    direct_draw_line(dst_fb, pitch_pixels, x, y, x + 13, y + 13, black);
    direct_draw_line(dst_fb, pitch_pixels, x, y + 18, x + 4, y + 14, black);
    direct_draw_line(dst_fb, pitch_pixels, x + 4, y + 14, x + 8, y + 22, black);
    direct_draw_line(dst_fb, pitch_pixels, x + 8, y + 22, x + 11, y + 20, black);
    direct_draw_line(dst_fb, pitch_pixels, x + 11, y + 20, x + 7, y + 13, black);
    direct_draw_line(dst_fb, pitch_pixels, x + 7, y + 13, x + 13, y + 13, black);
    direct_draw_line(dst_fb, pitch_pixels, x + 2, y + 3, x + 2, y + 14, white);
    direct_draw_line(dst_fb, pitch_pixels, x + 2, y + 3, x + 10, y + 11, white);
    direct_draw_line(dst_fb, pitch_pixels, x + 3, y + 14, x + 6, y + 12, white);
    direct_draw_line(dst_fb, pitch_pixels, x + 6, y + 12, x + 10, y + 19, white);

    if (state != NULL) {
        state->valid = true;
        state->left = clamp_int(x, 0, g_fb_width - 1);
        state->top = clamp_int(y, 0, g_fb_height - 1);
        state->right = clamp_int(x + 14, 0, g_fb_width - 1);
        state->bottom = clamp_int(y + 23, 0, g_fb_height - 1);
    }
}

static bool direct_draw_server_cursor(uint32_t *dst_fb,
                                      int pitch_pixels,
                                      const XbRdpPointerImage *cursor,
                                      int pointer_x,
                                      int pointer_y,
                                      XbRdpDirectCursorState *state)
{
    int draw_x;
    int draw_y;

    if (cursor == NULL || !cursor->valid || !cursor->visible ||
        cursor->width == 0 || cursor->height == 0 ||
        cursor->width > XBRDP_POINTER_MAX_WIDTH ||
        cursor->height > XBRDP_POINTER_MAX_HEIGHT) {
        return false;
    }

    draw_x = pointer_x - cursor->hot_x;
    draw_y = pointer_y - cursor->hot_y;
    for (int y = 0; y < (int)cursor->height; ++y) {
        int dst_y = draw_y + y;
        if (dst_y < 0 || dst_y >= g_fb_height) {
            continue;
        }
        for (int x = 0; x < (int)cursor->width; ++x) {
            int dst_x = draw_x + x;
            uint32_t pixel = cursor->pixels[y * XBRDP_POINTER_MAX_WIDTH + x];
            if (dst_x < 0 || dst_x >= g_fb_width || (pixel >> 24) == 0) {
                continue;
            }
            dst_fb[dst_y * pitch_pixels + dst_x] = pixel & 0x00ffffffu;
        }
    }

    if (state != NULL) {
        state->valid = true;
        state->left = clamp_int(draw_x, 0, g_fb_width - 1);
        state->top = clamp_int(draw_y, 0, g_fb_height - 1);
        state->right = clamp_int(draw_x + cursor->width - 1, 0, g_fb_width - 1);
        state->bottom = clamp_int(draw_y + cursor->height - 1, 0, g_fb_height - 1);
    }
    return true;
}

static void draw_overlay_content(XbRdpOverlayTarget *target,
                                 XbRdpOverlayMode mode,
                                 const XbRdpProbeResult *probe,
                                 const XbRdpTlsMcsResult *tls_mcs,
                                 bool tls_attempted,
                                 int net_status,
                                 const XbRdpUsbInputState *usb_input,
                                 const XbRdpPerfStats *perf);

static void direct_add_overlay_bounds(XbRdpDirtyRect *rect, XbRdpOverlayMode mode)
{
    if (mode == XBRDP_OVERLAY_FULL) {
        dirty_rect_add_bounds(rect, 12, 12, 627, 321);
    } else if (mode == XBRDP_OVERLAY_PERF) {
        dirty_rect_add_bounds(rect, 8, 8, 623, 283);
    } else if (mode == XBRDP_OVERLAY_MINIMAL) {
        dirty_rect_add_bounds(rect, 8, 8, 559, 63);
    }
}

static void direct_get_overlay_bounds(XbRdpDirtyRect *rect, XbRdpOverlayMode mode)
{
    dirty_rect_reset(rect);
    direct_add_overlay_bounds(rect, mode);
}

static bool direct_get_cursor_bounds(const XbRdpPointerImage *cursor,
                                     int pointer_x,
                                     int pointer_y,
                                     XbRdpDirtyRect *rect)
{
    int draw_x = pointer_x;
    int draw_y = pointer_y;
    int draw_w = 15;
    int draw_h = 24;

    dirty_rect_reset(rect);
    if (cursor != NULL && cursor->valid && cursor->visible &&
        cursor->width > 0 && cursor->height > 0 &&
        cursor->width <= XBRDP_POINTER_MAX_WIDTH &&
        cursor->height <= XBRDP_POINTER_MAX_HEIGHT) {
        draw_x = pointer_x - cursor->hot_x;
        draw_y = pointer_y - cursor->hot_y;
        draw_w = (int)cursor->width;
        draw_h = (int)cursor->height;
    }

    dirty_rect_add_bounds(rect,
                          draw_x,
                          draw_y,
                          draw_x + draw_w - 1,
                          draw_y + draw_h - 1);
    return rect->valid;
}

static unsigned int direct_draw_overlay(uint32_t *dst_fb,
                                        int pitch_pixels,
                                        XbRdpOverlayMode mode,
                                        const XbRdpProbeResult *probe,
                                        const XbRdpTlsMcsResult *tls_mcs,
                                        bool tls_attempted,
                                        int net_status,
                                        const XbRdpUsbInputState *usb_input,
                                        const XbRdpPerfStats *perf)
{
    unsigned int overlay_start;
    XbRdpOverlayTarget target;

    if (mode == XBRDP_OVERLAY_HIDDEN || dst_fb == NULL || pitch_pixels <= 0) {
        return 0;
    }

    memset(&target, 0, sizeof(target));
    target.framebuffer = dst_fb;
    target.pitch_pixels = pitch_pixels;
    target.direct = true;

    overlay_start = SDL_GetTicks();
    draw_overlay_content(&target, mode, probe, tls_mcs, tls_attempted,
                         net_status, usb_input, perf);
    return SDL_GetTicks() - overlay_start;
}

static bool direct_present_frame(const XbRdpDirtyRectList *remote_rects,
                                 const XbRdpDirtyRect *remote_bounds,
                                 bool full_remote,
                                 bool pointer_changed,
                                 bool overlay_refresh,
                                 XbRdpOverlayMode overlay_mode,
                                 const XbRdpProbeResult *probe,
                                 const XbRdpTlsMcsResult *tls_mcs,
                                 bool tls_attempted,
                                 int net_status,
                                 const XbRdpUsbInputState *usb_input,
                                 XbRdpPerfStats *perf,
                                 const XbRdpPointerImage *cursor,
                                 int pointer_x,
                                 int pointer_y,
                                 XbRdpDirectCursorState *cursor_state,
                                 int *fail_reason,
                                 unsigned int *overlay_elapsed,
                                 int *video_rect_count)
{
    VIDEO_MODE vm = XVideoGetMode();
    uint32_t *dst_fb;
    XbRdpDirtyRectList compose_rects;
    XbRdpDirtyRectList video_rects;
    XbRdpDirtyRect old_cursor_rect;
    XbRdpDirtyRect new_cursor_rect;
    XbRdpDirtyRect overlay_rect;
    bool overlay_draw_needed = false;
    bool cursor_draw_needed = false;

    if (fail_reason != NULL) {
        *fail_reason = 0;
    }
    if (overlay_elapsed != NULL) {
        *overlay_elapsed = 0;
    }
    if (video_rect_count != NULL) {
        *video_rect_count = 0;
    }

    if (!direct_present_supported()) {
        if (fail_reason != NULL) {
            *fail_reason = 1;
        }
        return false;
    }

    dst_fb = (uint32_t *)XVideoGetFB();
    if (dst_fb == NULL) {
        if (fail_reason != NULL) {
            *fail_reason = 2;
        }
        return false;
    }

    dirty_rect_list_reset(&compose_rects);
    dirty_rect_list_reset(&video_rects);
    dirty_rect_reset(&old_cursor_rect);
    dirty_rect_reset(&new_cursor_rect);
    direct_get_overlay_bounds(&overlay_rect, overlay_mode);
    direct_get_cursor_bounds(cursor, pointer_x, pointer_y, &new_cursor_rect);

    if (full_remote) {
        dirty_rect_list_add_bounds(&compose_rects, 0, 0, g_fb_width - 1, g_fb_height - 1);
        dirty_rect_list_add_bounds(&video_rects, 0, 0, g_fb_width - 1, g_fb_height - 1);
    } else if (remote_rects != NULL && remote_rects->count > 0) {
        for (int i = 0; i < remote_rects->count; ++i) {
            dirty_rect_list_add_rect(&compose_rects, &remote_rects->rects[i]);
            dirty_rect_list_add_rect(&video_rects, &remote_rects->rects[i]);
        }
    } else if (remote_bounds != NULL && remote_bounds->valid) {
        dirty_rect_list_add_rect(&compose_rects, remote_bounds);
        dirty_rect_list_add_rect(&video_rects, remote_bounds);
    }

    if (cursor_state != NULL && cursor_state->valid && pointer_changed) {
        dirty_rect_add_bounds(&old_cursor_rect,
                              cursor_state->left,
                              cursor_state->top,
                              cursor_state->right,
                              cursor_state->bottom);
        dirty_rect_list_add_rect(&compose_rects, &old_cursor_rect);
        dirty_rect_list_add_rect(&video_rects, &old_cursor_rect);
    }

    cursor_draw_needed =
        pointer_changed ||
        dirty_rect_list_intersects(&video_rects, &new_cursor_rect) ||
        (overlay_refresh && dirty_rect_intersects(&overlay_rect, &new_cursor_rect));
    if (cursor_draw_needed) {
        dirty_rect_list_add_rect(&compose_rects, &new_cursor_rect);
        dirty_rect_list_add_rect(&video_rects, &new_cursor_rect);
    }

    if (overlay_mode != XBRDP_OVERLAY_HIDDEN) {
        overlay_draw_needed = full_remote ||
                              overlay_refresh ||
                              dirty_rect_list_intersects(&video_rects, &overlay_rect) ||
                              dirty_rect_intersects(&old_cursor_rect, &overlay_rect);
        if (overlay_refresh) {
            dirty_rect_list_add_rect(&compose_rects, &overlay_rect);
            dirty_rect_list_add_rect(&video_rects, &overlay_rect);
        }
    }

    if (video_rects.count <= 0) {
        return true;
    }

    if (g_direct_remote_fast_copy &&
        !full_remote &&
        !overlay_draw_needed &&
        !cursor_draw_needed) {
        direct_copy_remote_rect_list_to_shadow_and_video(dst_fb,
                                                         vm.width,
                                                         &video_rects);
        XVideoFlushFB();
        if (perf != NULL) {
            ++perf->direct_fast_copy_present_count;
        }
        if (video_rect_count != NULL) {
            *video_rect_count = video_rects.count;
        }
        return true;
    }

    direct_copy_remote_rect_list_to_shadow(&compose_rects);
    if (overlay_draw_needed) {
        if (overlay_elapsed != NULL) {
            *overlay_elapsed = direct_draw_overlay(direct_framebuffer,
                                                   g_fb_width,
                                                   overlay_mode,
                                                   probe,
                                                   tls_mcs,
                                                   tls_attempted,
                                                   net_status,
                                                   usb_input,
                                                   perf);
        } else {
            direct_draw_overlay(direct_framebuffer,
                                g_fb_width,
                                overlay_mode,
                                probe,
                                tls_mcs,
                                tls_attempted,
                                net_status,
                                usb_input,
                                perf);
        }
    }

    if (cursor_state != NULL) {
        cursor_state->valid = false;
    }
    if (!direct_draw_server_cursor(direct_framebuffer,
                                   g_fb_width,
                                   cursor,
                                   pointer_x,
                                   pointer_y,
                                   cursor_state)) {
        direct_draw_local_cursor(direct_framebuffer,
                                 g_fb_width,
                                 pointer_x,
                                 pointer_y,
                                 cursor_state);
    }

    direct_copy_shadow_rect_list_to_video(dst_fb, vm.width, &video_rects);
    XVideoFlushFB();
    if (video_rect_count != NULL) {
        *video_rect_count = video_rects.count;
    }
    return true;
}

static bool direct_present_local_ui(bool full_present,
                                    bool pointer_changed,
                                    int pointer_x,
                                    int pointer_y,
                                    XbRdpDirectCursorState *cursor_state,
                                    int *video_rect_count)
{
    VIDEO_MODE vm = XVideoGetMode();
    uint32_t *dst_fb;
    XbRdpDirtyRectList compose_rects;
    XbRdpDirtyRectList video_rects;
    XbRdpDirtyRect old_cursor_rect;
    XbRdpDirtyRect new_cursor_rect;

    if (video_rect_count != NULL) {
        *video_rect_count = 0;
    }
    if (!direct_present_supported()) {
        return false;
    }

    dst_fb = (uint32_t *)XVideoGetFB();
    if (dst_fb == NULL) {
        return false;
    }

    dirty_rect_list_reset(&compose_rects);
    dirty_rect_list_reset(&video_rects);
    dirty_rect_reset(&old_cursor_rect);
    dirty_rect_reset(&new_cursor_rect);

    if (full_present) {
        dirty_rect_list_add_bounds(&compose_rects,
                                   0,
                                   0,
                                   g_fb_width - 1,
                                   g_fb_height - 1);
        dirty_rect_list_add_bounds(&video_rects,
                                   0,
                                   0,
                                   g_fb_width - 1,
                                   g_fb_height - 1);
    }

    direct_get_cursor_bounds(NULL, pointer_x, pointer_y, &new_cursor_rect);
    if (cursor_state != NULL && cursor_state->valid && pointer_changed) {
        dirty_rect_add_bounds(&old_cursor_rect,
                              cursor_state->left,
                              cursor_state->top,
                              cursor_state->right,
                              cursor_state->bottom);
        dirty_rect_list_add_rect(&compose_rects, &old_cursor_rect);
        dirty_rect_list_add_rect(&video_rects, &old_cursor_rect);
    }
    if (full_present || pointer_changed) {
        dirty_rect_list_add_rect(&compose_rects, &new_cursor_rect);
        dirty_rect_list_add_rect(&video_rects, &new_cursor_rect);
    }

    if (video_rects.count <= 0) {
        return true;
    }

    direct_copy_remote_rect_list_to_shadow(&compose_rects);
    if (cursor_state != NULL) {
        cursor_state->valid = false;
    }
    direct_draw_local_cursor(direct_framebuffer,
                             g_fb_width,
                             pointer_x,
                             pointer_y,
                             cursor_state);
    direct_copy_shadow_rect_list_to_video(dst_fb, vm.width, &video_rects);
    XVideoFlushFB();
    if (video_rect_count != NULL) {
        *video_rect_count = video_rects.count;
    }
    return true;
}

static void draw_status_overlay(XbRdpOverlayTarget *target,
                                const XbRdpProbeResult *probe,
                                const XbRdpTlsMcsResult *tls_mcs,
                                bool tls_attempted,
                                int net_status,
                                const XbRdpUsbInputState *usb_input)
{
    char line[128];
    uint32_t text_color = 0x00ffffffu;

    overlay_fill_rect(target, 12, 12, 616, 310, 0x00000000u, 190);
#if XBRDP_NET_USE_STATIC
    snprintf(line, sizeof(line), "NET %d STATIC IP %s  RDP %s:%d",
             net_status,
             ip4addr_ntoa(netif_ip4_addr(g_pnetif)),
             XBRDP_SERVER_HOST,
             XBRDP_SERVER_PORT);
#else
    snprintf(line, sizeof(line), "NET %d DHCP IP %s  RDP %s:%d",
             net_status,
             ip4addr_ntoa(netif_ip4_addr(g_pnetif)),
             XBRDP_SERVER_HOST,
             XBRDP_SERVER_PORT);
#endif
    overlay_draw_text(target, 24, 24, line, 1, text_color);

    snprintf(line, sizeof(line), "VID %dx%d REQ %dx%d%s RDP %dx%d",
             g_display_width,
             g_display_height,
             g_display_requested_width,
             g_display_requested_height,
             g_display_fallback_used ? " FB" : "",
             g_fb_width,
             g_fb_height);
    overlay_draw_text(target, 24, 44, line, 1, text_color);

    snprintf(line, sizeof(line), "ENC %08lx AV%d P%d H%d I%d M%d B%dx%d",
             (unsigned long)g_video_diag.encoder_settings,
             g_video_diag.adapter,
             g_video_diag.allow_480p,
             g_video_diag.allow_720p,
             g_video_diag.allow_1080i,
             g_video_diag.mode_count,
             g_video_diag.best_width,
             g_video_diag.best_height);
    overlay_draw_text(target, 24, 64, line, 1, text_color);

    snprintf(line, sizeof(line), "PROBE %s SOCK %d TPKT %u",
             XbRdpProbeStatus_Name(probe->status),
             probe->socket_error,
             probe->tpkt_length);
    overlay_draw_text(target, 24, 84, line, 1, text_color);

    if (tls_attempted) {
        snprintf(line, sizeof(line), "TLS/MCS %s  TLSERR %d  SOCK %d",
                 XbRdpTlsStatus_Name(tls_mcs->status),
                 tls_mcs->tls_error,
                 tls_mcs->socket_error);
        overlay_draw_text(target, 24, 104, line, 1, text_color);

        snprintf(line, sizeof(line), "TLS 0x%04x CIPHER 0x%04x JOIN %u",
                 tls_mcs->tls_version,
                 tls_mcs->tls_cipher_suite,
                 tls_mcs->join_count);
        overlay_draw_text(target, 24, 124, line, 1, text_color);

        snprintf(line, sizeof(line), "LIC %s %dB ERR 0x%08lx ST 0x%08lx",
                 XbRdpServerPduKind_Name(tls_mcs->license_response.kind),
                 tls_mcs->license_response_len,
                 (unsigned long)tls_mcs->license_response.license_error_code,
                 (unsigned long)tls_mcs->license_response.license_state_transition);
        overlay_draw_text(target, 24, 144, line, 1, text_color);

        snprintf(line, sizeof(line), "DEMAND %dB SHARE 0x%08lx CONF %dB",
                 tls_mcs->demand_active_len,
                 (unsigned long)tls_mcs->demand_active.share_id,
                 tls_mcs->confirm_active_len);
        overlay_draw_text(target, 24, 164, line, 1, text_color);

        snprintf(line, sizeof(line), "SERVER %s %dB ACT %d TYPE2 0x%02x",
                 XbRdpServerPduKind_Name(tls_mcs->server_response.kind),
                 tls_mcs->server_response_len,
                 tls_mcs->activation_response_count,
                 tls_mcs->server_response.data_pdu_type2);
        overlay_draw_text(target, 24, 184, line, 1, text_color);

        snprintf(line, sizeof(line), "LIVE %d UPDATE %d INPUT %d",
                 tls_mcs->live_pdu_count,
                 tls_mcs->update_pdu_count,
                 tls_mcs->input_event_count);
        overlay_draw_text(target, 24, 204, line, 1, text_color);

        snprintf(line, sizeof(line), "USB K%d M%d C%d R%lu E%lu SPD %d ERR %d",
                 XbRdpUsbInput_KeyboardCount(usb_input),
                 XbRdpUsbInput_MouseCount(usb_input),
                 XbRdpUsbInput_ControllerCount(usb_input),
                 XbRdpUsbInput_ReportCount(usb_input),
                 XbRdpUsbInput_EventCount(usb_input),
                 XbRdpUsbInput_MouseSpeedPercent(usb_input),
                 XbRdpUsbInput_LastError(usb_input));
        overlay_draw_text(target, 24, 224, line, 1, text_color);

        snprintf(line, sizeof(line), "PAD R%lu E%lu SPD %d PTR %d",
                 XbRdpUsbInput_ControllerReportCount(usb_input),
                 XbRdpUsbInput_ControllerEventCount(usb_input),
                 XbRdpUsbInput_ControllerSpeedPercent(usb_input),
                 tls_mcs->pointer_update_count);
        overlay_draw_text(target, 24, 244, line, 1, text_color);

        snprintf(line, sizeof(line), "BMP %u U%u C%u %ubpp FP %02x/%02x",
                 tls_mcs->server_response.bitmap_rect_count,
                 tls_mcs->server_response.bitmap_uncompressed_count,
                 tls_mcs->server_response.bitmap_compressed_count,
                 tls_mcs->server_response.bitmap_first_bpp,
                 tls_mcs->server_response.fastpath_update_header,
                 tls_mcs->server_response.fastpath_compression_flags);
        overlay_draw_text(target, 24, 264, line, 1, text_color);

        snprintf(line, sizeof(line), "PTR T%u V%u C%u I%u K%u H%u M%u %ux%u",
                 tls_mcs->pointer_response.pointer_update_type,
                 tls_mcs->pointer_response.pointer_visible,
                 tls_mcs->pointer_response.pointer_cache_index,
                 tls_mcs->active_pointer != NULL ? tls_mcs->active_pointer->valid : 0,
                 tls_mcs->pointer_cache_valid_count,
                 tls_mcs->pointer_cache_hit_count,
                 tls_mcs->pointer_cache_miss_count,
                 tls_mcs->active_pointer != NULL ? tls_mcs->active_pointer->width : 0,
                 tls_mcs->active_pointer != NULL ? tls_mcs->active_pointer->height : 0);
        overlay_draw_text(target, 24, 284, line, 1, text_color);
    } else {
        overlay_draw_text(target, 24, 104, "TLS/MCS not attempted", 1, text_color);
        snprintf(line, sizeof(line), "USB K%d M%d C%d R%lu E%lu SPD %d ERR %d",
                 XbRdpUsbInput_KeyboardCount(usb_input),
                 XbRdpUsbInput_MouseCount(usb_input),
                 XbRdpUsbInput_ControllerCount(usb_input),
                 XbRdpUsbInput_ReportCount(usb_input),
                 XbRdpUsbInput_EventCount(usb_input),
                 XbRdpUsbInput_MouseSpeedPercent(usb_input),
                 XbRdpUsbInput_LastError(usb_input));
        overlay_draw_text(target, 24, 124, line, 1, text_color);
    }
}

static void draw_minimal_overlay(XbRdpOverlayTarget *target,
                                 const XbRdpTlsMcsResult *tls_mcs,
                                 bool tls_attempted,
                                 int net_status,
                                 const XbRdpUsbInputState *usb_input)
{
    char line[128];
    uint32_t text_color = 0x00ffffffu;

    overlay_fill_rect(target, 8, 8, 552, 56, 0x00000000u, 160);
    snprintf(line, sizeof(line), "NET %d %s IP %s",
             net_status,
             session_state_name(tls_mcs, tls_attempted),
             ip4addr_ntoa(netif_ip4_addr(g_pnetif)));
    overlay_draw_text(target, 16, 16, line, 1, text_color);

    snprintf(line, sizeof(line), "UPD %d P%d IN %d  K%d M%d C%d COPY %c T%lu",
             tls_mcs != NULL ? tls_mcs->update_pdu_count : 0,
             tls_mcs != NULL ? tls_mcs->pointer_update_count : 0,
             tls_mcs != NULL ? tls_mcs->input_event_count : 0,
             XbRdpUsbInput_KeyboardCount(usb_input),
             XbRdpUsbInput_MouseCount(usb_input),
             XbRdpUsbInput_ControllerCount(usb_input),
             g_direct_remote_fast_copy ? 'F' : 'C',
             g_render_copy_toggle_count);
    overlay_draw_text(target, 16, 36, line, 1, text_color);
}

static void draw_perf_overlay(XbRdpOverlayTarget *target,
                              const XbRdpTlsMcsResult *tls_mcs,
                              bool tls_attempted,
                              int net_status,
                              const XbRdpUsbInputState *usb_input,
                              const XbRdpPerfStats *perf)
{
    char line[128];
    uint32_t text_color = 0x00ffffffu;

    overlay_fill_rect(target, 8, 8, 616, 276, 0x00000000u, 170);
    snprintf(line, sizeof(line), "NET %d %s IP %s  %dx%d",
             net_status,
             session_state_name(tls_mcs, tls_attempted),
             ip4addr_ntoa(netif_ip4_addr(g_pnetif)),
             g_display_width,
             g_display_height);
    overlay_draw_text(target, 16, 16, line, 1, text_color);

    snprintf(line, sizeof(line), "RATE U%d/s R%d/s KB%d/s PTR%d/s IN%d/s",
             perf != NULL ? perf->update_per_sec : 0,
             perf != NULL ? perf->rect_per_sec : 0,
             perf != NULL ? perf->bitmap_kb_per_sec : 0,
             perf != NULL ? perf->pointer_per_sec : 0,
             perf != NULL ? perf->input_per_sec : 0);
    overlay_draw_text(target, 16, 36, line, 1, text_color);

    snprintf(line, sizeof(line), "TOTAL LIVE %d UPD %d RECT %lu KB %lu IN %d",
             tls_mcs != NULL ? tls_mcs->live_pdu_count : 0,
             tls_mcs != NULL ? tls_mcs->update_pdu_count : 0,
             perf != NULL ? perf->bitmap_rect_total : 0,
             perf != NULL ? perf->bitmap_byte_total / 1024u : 0,
             tls_mcs != NULL ? tls_mcs->input_event_count : 0);
    overlay_draw_text(target, 16, 56, line, 1, text_color);

    snprintf(line, sizeof(line), "CUR PTR%d T%u C%u I%u K%u H%u M%u %ux%u",
             tls_mcs != NULL ? tls_mcs->pointer_update_count : 0,
             tls_mcs != NULL ? tls_mcs->pointer_response.pointer_update_type : 0,
             tls_mcs != NULL ? tls_mcs->pointer_response.pointer_cache_index : 0,
             tls_mcs != NULL && tls_mcs->active_pointer != NULL ?
                 tls_mcs->active_pointer->valid : 0,
             tls_mcs != NULL ? tls_mcs->pointer_cache_valid_count : 0,
             tls_mcs != NULL ? tls_mcs->pointer_cache_hit_count : 0,
             tls_mcs != NULL ? tls_mcs->pointer_cache_miss_count : 0,
             tls_mcs != NULL && tls_mcs->active_pointer != NULL ?
                 tls_mcs->active_pointer->width : 0,
             tls_mcs != NULL && tls_mcs->active_pointer != NULL ?
                 tls_mcs->active_pointer->height : 0);
    overlay_draw_text(target, 16, 76, line, 1, text_color);

    snprintf(line, sizeof(line), "USB K%d M%d C%d R%lu E%lu MSPD %d CSPD %d",
             XbRdpUsbInput_KeyboardCount(usb_input),
             XbRdpUsbInput_MouseCount(usb_input),
             XbRdpUsbInput_ControllerCount(usb_input),
             XbRdpUsbInput_ReportCount(usb_input),
             XbRdpUsbInput_EventCount(usb_input),
             XbRdpUsbInput_MouseSpeedPercent(usb_input),
             XbRdpUsbInput_ControllerSpeedPercent(usb_input));
    overlay_draw_text(target, 16, 96, line, 1, text_color);

    snprintf(line, sizeof(line), "BMP LAST %u RECT U%u C%u %ubpp %dB FP %02x/%02x",
             perf != NULL ? perf->last_bitmap_response.bitmap_rect_count : 0,
             perf != NULL ? perf->last_bitmap_response.bitmap_uncompressed_count : 0,
             perf != NULL ? perf->last_bitmap_response.bitmap_compressed_count : 0,
             perf != NULL ? perf->last_bitmap_response.bitmap_first_bpp : 0,
             perf != NULL ? perf->last_bitmap_response_len : 0,
             perf != NULL ? perf->last_bitmap_response.fastpath_update_header : 0,
             perf != NULL ? perf->last_bitmap_response.fastpath_compression_flags : 0);
    overlay_draw_text(target, 16, 116, line, 1, text_color);

    snprintf(line, sizeof(line), "UPL %c %dx%d R%lu F%lu",
             perf != NULL && perf->last_upload_full ? 'F' : 'R',
             perf != NULL ? perf->last_upload_width : 0,
             perf != NULL ? perf->last_upload_height : 0,
             perf != NULL ? perf->texture_rect_upload_count : 0,
             perf != NULL ? perf->texture_full_upload_count : 0);
    overlay_draw_text(target, 16, 136, line, 1, text_color);

    snprintf(line, sizeof(line), "TIM T%d P%d D%d U%d G%d O%d V%d",
             perf != NULL ? perf->read_ms_per_sec : 0,
             perf != NULL ? perf->pdu_ms_per_sec : 0,
             perf != NULL ? perf->decode_ms_per_sec : 0,
             perf != NULL ? perf->upload_ms_per_sec : 0,
             perf != NULL ? perf->render_ms_per_sec : 0,
             perf != NULL ? perf->overlay_ms_per_sec : 0,
             perf != NULL ? perf->present_ms_per_sec : 0);
    overlay_draw_text(target, 16, 156, line, 1, text_color);

    snprintf(line, sizeof(line), "LAST T/P/D/U/G/O/V %d/%d/%d/%d/%d/%d/%dms",
             perf != NULL ? perf->last_read_ms : 0,
             perf != NULL ? perf->last_pdu_ms : 0,
             perf != NULL ? perf->last_decode_ms : 0,
             perf != NULL ? perf->last_upload_ms : 0,
             perf != NULL ? perf->last_render_ms : 0,
             perf != NULL ? perf->last_overlay_ms : 0,
             perf != NULL ? perf->last_present_ms : 0);
    overlay_draw_text(target, 16, 176, line, 1, text_color);

    snprintf(line,
             sizeof(line),
             "DRAW R%d S%d D%d V%d L%d DT%lu DA%lu DF%lu FR%d DI%lu DL%d %c B%lu Q%d",
             perf != NULL ? perf->render_per_sec : 0,
             perf != NULL ? perf->render_skip_per_sec : 0,
             perf != NULL ? perf->direct_present_per_sec : 0,
             perf != NULL ? perf->direct_video_rect_per_sec : 0,
             perf != NULL ? perf->last_direct_video_rect_count : 0,
             perf != NULL ? perf->direct_present_count : 0,
             perf != NULL ? perf->direct_present_attempt_count : 0,
             perf != NULL ? perf->direct_present_fail_count : 0,
             perf != NULL ? perf->last_direct_present_fail_reason : 0,
             perf != NULL ? perf->direct_present_idle_skip_count : 0,
             perf != NULL ? perf->last_direct_present_ms : 0,
             direct_present_supported() ? 'Y' : 'N',
             perf != NULL ? perf->read_budget_break_count : 0,
             perf != NULL ? perf->current_read_budget_ms : 0);
    overlay_draw_text(target, 16, 196, line, 1, text_color);

    snprintf(line, sizeof(line), "UPD LAST %s %dB T2 %02x FP %02x/%02x",
             tls_mcs != NULL ? XbRdpServerPduKind_Name(tls_mcs->server_response.kind)
                             : "none",
             tls_mcs != NULL ? tls_mcs->server_response_len : 0,
             tls_mcs != NULL ? tls_mcs->server_response.data_pdu_type2 : 0,
             tls_mcs != NULL ? tls_mcs->server_response.fastpath_update_header : 0,
             tls_mcs != NULL ? tls_mcs->server_response.fastpath_compression_flags : 0);
    overlay_draw_text(target, 16, 216, line, 1, text_color);

    snprintf(line, sizeof(line), "MODE REQ %dx%d RDP %dx%d%s COPY %s T%lu F%lu",
             g_display_requested_width,
             g_display_requested_height,
             g_fb_width,
             g_fb_height,
             g_display_fallback_used ? " FALLBACK" : "",
             render_copy_mode_name(),
             g_render_copy_toggle_count,
             perf != NULL ? perf->direct_fast_copy_present_count : 0);
    overlay_draw_text(target, 16, 236, line, 1, text_color);
}

static void draw_overlay_content(XbRdpOverlayTarget *target,
                                 XbRdpOverlayMode mode,
                                 const XbRdpProbeResult *probe,
                                 const XbRdpTlsMcsResult *tls_mcs,
                                 bool tls_attempted,
                                 int net_status,
                                 const XbRdpUsbInputState *usb_input,
                                 const XbRdpPerfStats *perf)
{
    if (mode == XBRDP_OVERLAY_FULL) {
        draw_status_overlay(target, probe, tls_mcs, tls_attempted, net_status, usb_input);
    } else if (mode == XBRDP_OVERLAY_PERF) {
        draw_perf_overlay(target, tls_mcs, tls_attempted, net_status, usb_input, perf);
    } else if (mode == XBRDP_OVERLAY_MINIMAL) {
        draw_minimal_overlay(target, tls_mcs, tls_attempted, net_status, usb_input);
    }
}

static int overlay_cache_height_for_display(void)
{
    return g_display_height < 320 ? g_display_height : 320;
}

static void overlay_cache_destroy(XbRdpOverlayCache *cache)
{
    if (cache != NULL && cache->texture != NULL) {
        SDL_DestroyTexture(cache->texture);
        cache->texture = NULL;
    }
    if (cache != NULL) {
        cache->valid = false;
    }
}

static void overlay_cache_init(XbRdpOverlayCache *cache, SDL_Renderer *renderer)
{
    if (cache == NULL) {
        return;
    }

    memset(cache, 0, sizeof(*cache));
    cache->width = g_display_width;
    cache->height = overlay_cache_height_for_display();
    cache->mode = XBRDP_OVERLAY_HIDDEN;
    cache->texture = SDL_CreateTexture(renderer,
                                       SDL_PIXELFORMAT_ARGB8888,
                                       SDL_TEXTUREACCESS_TARGET,
                                       cache->width,
                                       cache->height);
    if (cache->texture == NULL) {
        debugPrint("Overlay cache texture failed: %s\n", SDL_GetError());
        return;
    }

    SDL_SetTextureBlendMode(cache->texture, SDL_BLENDMODE_BLEND);
    if (SDL_SetRenderTarget(renderer, cache->texture) != 0) {
        debugPrint("Overlay render target failed: %s\n", SDL_GetError());
        overlay_cache_destroy(cache);
        return;
    }

    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_NONE);
    SDL_SetRenderDrawColor(renderer, 0, 0, 0, 0);
    SDL_RenderClear(renderer);
    SDL_SetRenderTarget(renderer, NULL);
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
}

static bool recreate_video_resources(SDL_Window **window,
                                     SDL_Renderer **renderer,
                                     SDL_Texture **texture,
                                     XbRdpOverlayCache *overlay_cache)
{
    if (texture != NULL && *texture != NULL) {
        SDL_DestroyTexture(*texture);
        *texture = NULL;
    }
    overlay_cache_destroy(overlay_cache);
    if (renderer != NULL && *renderer != NULL) {
        SDL_DestroyRenderer(*renderer);
        *renderer = NULL;
    }
    if (window != NULL && *window != NULL) {
        SDL_DestroyWindow(*window);
        *window = NULL;
    }

    select_video_mode();

    if (window == NULL || renderer == NULL || texture == NULL) {
        return false;
    }

    *window = SDL_CreateWindow("xbrdp client",
                               SDL_WINDOWPOS_UNDEFINED,
                               SDL_WINDOWPOS_UNDEFINED,
                               g_display_width,
                               g_display_height,
                               SDL_WINDOW_SHOWN);
    if (*window == NULL) {
        debugPrint("SDL window failed: %s\n", SDL_GetError());
        return false;
    }

    *renderer = SDL_CreateRenderer(*window, -1, 0);
    if (*renderer == NULL) {
        debugPrint("SDL renderer failed: %s\n", SDL_GetError());
        return false;
    }

    *texture = SDL_CreateTexture(*renderer,
                                 SDL_PIXELFORMAT_ARGB8888,
                                 SDL_TEXTUREACCESS_STREAMING,
                                 g_fb_width,
                                 g_fb_height);
    if (*texture == NULL) {
        debugPrint("SDL texture failed: %s\n", SDL_GetError());
        return false;
    }

    overlay_cache_init(overlay_cache, *renderer);
    return true;
}

static void draw_overlay(SDL_Renderer *renderer,
                         XbRdpOverlayCache *cache,
                         XbRdpOverlayMode mode,
                         const XbRdpProbeResult *probe,
                         const XbRdpTlsMcsResult *tls_mcs,
                         bool tls_attempted,
                         int net_status,
                         const XbRdpUsbInputState *usb_input,
                         const XbRdpPerfStats *perf,
                         unsigned int tick)
{
    bool refresh;
    XbRdpOverlayTarget target;

    if (mode == XBRDP_OVERLAY_HIDDEN) {
        return;
    }

    memset(&target, 0, sizeof(target));
    target.renderer = renderer;

    if (cache == NULL || cache->texture == NULL) {
        draw_overlay_content(&target, mode, probe, tls_mcs, tls_attempted,
                             net_status, usb_input, perf);
        return;
    }

    refresh = !cache->valid ||
              cache->mode != mode ||
              tick - cache->last_update_tick >= XBRDP_OVERLAY_REFRESH_MS;
    if (refresh) {
        if (SDL_SetRenderTarget(renderer, cache->texture) != 0) {
            draw_overlay_content(&target, mode, probe, tls_mcs, tls_attempted,
                                 net_status, usb_input, perf);
            return;
        }

        SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_NONE);
        SDL_SetRenderDrawColor(renderer, 0, 0, 0, 0);
        SDL_RenderClear(renderer);
        SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
        draw_overlay_content(&target, mode, probe, tls_mcs, tls_attempted,
                             net_status, usb_input, perf);
        SDL_SetRenderTarget(renderer, NULL);
        SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
        cache->mode = mode;
        cache->last_update_tick = tick;
        cache->valid = true;
    }

    SDL_Rect dst = { 0, 0, cache->width, cache->height };
    SDL_RenderCopy(renderer, cache->texture, NULL, &dst);
}

static bool overlay_needs_render(const XbRdpOverlayCache *cache,
                                 XbRdpOverlayMode mode,
                                 unsigned int tick)
{
    if (mode == XBRDP_OVERLAY_HIDDEN) {
        return false;
    }

    if (cache == NULL || cache->texture == NULL) {
        return true;
    }

    return !cache->valid ||
           cache->mode != mode ||
           tick - cache->last_update_tick >= XBRDP_OVERLAY_REFRESH_MS;
}

static void reset_remote_framebuffers(bool *framebuffer_has_remote,
                                      bool *framebuffer_dirty)
{
    if (framebuffer_has_remote != NULL) {
        *framebuffer_has_remote = false;
    }
    if (framebuffer_dirty != NULL) {
        *framebuffer_dirty = false;
    }
    memset(rdp_framebuffer, 0, sizeof(rdp_framebuffer));
    memset(direct_framebuffer, 0, sizeof(direct_framebuffer));
}

static void reset_render_tracking(int *last_render_pointer_x,
                                  int *last_render_pointer_y,
                                  int *last_render_pointer_update_count,
                                  XbRdpOverlayMode *last_render_overlay_mode,
                                  unsigned int *last_direct_overlay_tick,
                                  XbRdpDirectCursorState *direct_cursor,
                                  XbRdpOverlayCache *overlay_cache)
{
    if (last_render_pointer_x != NULL) {
        *last_render_pointer_x = -1;
    }
    if (last_render_pointer_y != NULL) {
        *last_render_pointer_y = -1;
    }
    if (last_render_pointer_update_count != NULL) {
        *last_render_pointer_update_count = -1;
    }
    if (last_render_overlay_mode != NULL) {
        *last_render_overlay_mode = XBRDP_OVERLAY_HIDDEN;
    }
    if (last_direct_overlay_tick != NULL) {
        *last_direct_overlay_tick = 0;
    }
    if (direct_cursor != NULL) {
        memset(direct_cursor, 0, sizeof(*direct_cursor));
    }
    if (overlay_cache != NULL) {
        overlay_cache->valid = false;
    }
}

static bool session_status_should_disconnect(XbRdpTlsStatus status)
{
    return status != XBRDP_TLS_OK && status != XBRDP_TLS_READ_TIMEOUT;
}

static void disconnect_active_session(XbRdpSession **session,
                                      XbRdpAppState *app_state,
                                      XbRdpTlsStatus status,
                                      const XbRdpTlsMcsResult *tls_mcs,
                                      char *menu_message,
                                      size_t menu_message_size,
                                      bool *framebuffer_has_remote,
                                      bool *framebuffer_dirty,
                                      int *last_render_pointer_x,
                                      int *last_render_pointer_y,
                                      int *last_render_pointer_update_count,
                                      XbRdpOverlayMode *last_render_overlay_mode,
                                      unsigned int *last_direct_overlay_tick,
                                      XbRdpDirectCursorState *direct_cursor,
                                      XbRdpOverlayCache *overlay_cache)
{
    if (session != NULL && *session != NULL) {
        XbRdp_SessionClose(*session);
        *session = NULL;
    }
    if (app_state != NULL) {
        *app_state = XBRDP_APP_DISCONNECTED;
    }
    format_session_disconnect(status, tls_mcs, menu_message, menu_message_size);
    reset_remote_framebuffers(framebuffer_has_remote, framebuffer_dirty);
    reset_render_tracking(last_render_pointer_x,
                          last_render_pointer_y,
                          last_render_pointer_update_count,
                          last_render_overlay_mode,
                          last_direct_overlay_tick,
                          direct_cursor,
                          overlay_cache);
}

static void log_probe_result(const XbRdpProbeResult *result)
{
    uint8_t mcs_initial[768];
    int mcs_len;

    debugPrint("RDP probe... %s\n", XbRdpProbeStatus_Name(result->status));
    debugPrint("Requested... 0x%08lx (%s)\n",
               (unsigned long)result->requested_protocols,
               XbRdpProtocol_Name(result->requested_protocols));
    debugPrint("TPKT length. %u\n", result->tpkt_length);
    debugPrint("X.224 type.. 0x%02x\n", result->x224_type);

    if (result->status == XBRDP_PROBE_OK) {
        debugPrint("Selected.... 0x%08lx (%s)\n",
                   (unsigned long)result->selected_protocol,
                   XbRdpProtocol_Name(result->selected_protocol));
        mcs_len = XbRdp_BuildMcsConnectInitial(mcs_initial,
                                               sizeof(mcs_initial),
                                               g_fb_width,
                                               g_fb_height,
                                               XBRDP_DESKTOP_DEPTH,
                                               result->selected_protocol,
                                               "XBOXRDP");
        debugPrint("MCS initial. %d bytes\n", mcs_len);
        if (result->selected_protocol != XBRDP_PROTOCOL_RDP) {
            debugPrint("MCS waits... TLS transport required\n");
        }
    } else if (result->status == XBRDP_PROBE_NEGOTIATION_FAILURE) {
        debugPrint("Failure..... 0x%08lx (%s)\n",
                   (unsigned long)result->failure_code,
                   XbRdpFailure_Name(result->failure_code));
    } else if (result->socket_error != 0) {
        debugPrint("Socket errno %d\n", result->socket_error);
    }
}

static void log_tls_mcs_result(const XbRdpTlsMcsResult *result)
{
    uint16_t i;

    debugPrint("TLS/MCS..... %s\n", XbRdpTlsStatus_Name(result->status));
    debugPrint("TLS err..... %d\n", result->tls_error);
    debugPrint("TLS version. 0x%04x\n", result->tls_version);
    debugPrint("TLS cipher.. 0x%04x\n", result->tls_cipher_suite);
    debugPrint("MCS request. %d bytes\n", result->mcs_request_len);
    debugPrint("MCS response %d bytes\n", result->mcs_response_len);
    debugPrint("MCS parse... %s\n", XbRdpMcsStatus_Name(result->mcs.status));

    if (result->status == XBRDP_TLS_OK) {
        debugPrint("Server core. 0x%08lx\n", (unsigned long)result->mcs.server_core_version);
        debugPrint("Server proto 0x%08lx\n", (unsigned long)result->mcs.server_requested_protocols);
        debugPrint("Encrypt..... method 0x%08lx level 0x%08lx\n",
                   (unsigned long)result->mcs.encryption_method,
                   (unsigned long)result->mcs.encryption_level);
        debugPrint("IO channel.. %u\n", result->mcs.io_channel_id);
        debugPrint("Channels.... %u\n", result->mcs.channel_count);
        debugPrint("User channel %u\n", result->attach.user_channel_id);
        debugPrint("Joined...... %u\n", result->join_count);
        for (i = 0; i < result->join_count && i < XBRDP_TLS_MAX_JOIN_CHANNELS; ++i) {
            debugPrint("Join[%u]..... %u\n", i, result->joined_channels[i]);
        }
        debugPrint("Client info. %d bytes\n", result->client_info_len);
        debugPrint("License rsp. %s %d bytes\n",
                   XbRdpServerPduKind_Name(result->license_response.kind),
                   result->license_response_len);
        debugPrint("License err. 0x%08lx state 0x%08lx\n",
                   (unsigned long)result->license_response.license_error_code,
                   (unsigned long)result->license_response.license_state_transition);
        debugPrint("Server rsp.. %s %d bytes\n",
                   XbRdpServerPduKind_Name(result->server_response.kind),
                   result->server_response_len);
        debugPrint("Demand..... %d bytes share 0x%08lx\n",
                   result->demand_active_len,
                   (unsigned long)result->demand_active.share_id);
        debugPrint("Confirm.... %d bytes\n", result->confirm_active_len);
        debugPrint("Activation. %d responses\n", result->activation_response_count);
        debugPrint("Rsp channel. %u\n", result->server_response.channel_id);
        debugPrint("Rsp sec..... 0x%04x\n", result->server_response.security_flags);
        debugPrint("Rsp share... 0x%04x type2 0x%02x\n",
                   result->server_response.share_pdu_type,
                   result->server_response.data_pdu_type2);
    } else if (result->status == XBRDP_TLS_NEGOTIATION_FAILED) {
        debugPrint("Negotiate... %s\n", XbRdpProbeStatus_Name(result->negotiation.status));
        if (result->negotiation.status == XBRDP_PROBE_NEGOTIATION_FAILURE) {
            debugPrint("Failure..... 0x%08lx (%s)\n",
                       (unsigned long)result->negotiation.failure_code,
                       XbRdpFailure_Name(result->negotiation.failure_code));
        }
    } else if (result->status == XBRDP_TLS_ATTACH_FAILED) {
        debugPrint("Attach...... %s result %d\n",
                   XbRdpMcsStatus_Name(result->attach.status),
                   result->attach.mcs_result);
    } else if (result->status == XBRDP_TLS_CHANNEL_JOIN_FAILED) {
        debugPrint("Joined...... %u of %u\n", result->join_count, result->join_count);
        for (i = 0; i < result->join_count; ++i) {
            debugPrint("Join[%u]..... req %u got %u %s\n",
                       i,
                       result->joins[i].requested_channel_id,
                       result->joins[i].joined_channel_id,
                       XbRdpMcsStatus_Name(result->joins[i].status));
        }
    } else if (result->status == XBRDP_TLS_ACTIVATION_FAILED) {
        debugPrint("Demand..... %d bytes share 0x%08lx\n",
                   result->demand_active_len,
                   (unsigned long)result->demand_active.share_id);
        debugPrint("Confirm.... %d bytes\n", result->confirm_active_len);
        debugPrint("Activation. %d responses\n", result->activation_response_count);
        debugPrint("Server rsp.. %s %d bytes\n",
                   XbRdpServerPduKind_Name(result->server_response.kind),
                   result->server_response_len);
        debugPrint("Rsp share... 0x%04x type2 0x%02x\n",
                   result->server_response.share_pdu_type,
                   result->server_response.data_pdu_type2);
    } else if (result->status == XBRDP_TLS_SERVER_RESPONSE_FAILED) {
        debugPrint("Server rsp.. unknown %d bytes\n", result->server_response_len);
        debugPrint("MCS opcode.. %u\n", result->server_response.mcs_opcode);
        debugPrint("Rsp channel. %u\n", result->server_response.channel_id);
        debugPrint("Rsp sec..... 0x%04x\n", result->server_response.security_flags);
    } else if (result->socket_error != 0) {
        debugPrint("Socket errno %d\n", result->socket_error);
    }
}

static void prepare_tls_result(XbRdpTlsMcsResult *tls_mcs)
{
    XbRdpTlsMcsResult_Init(tls_mcs);
    memset(&active_pointer, 0, sizeof(active_pointer));
    memset(pointer_cache, 0, sizeof(pointer_cache));
    tls_mcs->active_pointer = &active_pointer;
    tls_mcs->pointer_cache = pointer_cache;
    tls_mcs->pointer_cache_count = XBRDP_POINTER_CACHE_SIZE;
}

static bool connect_profile(const XbRdpConnectionProfile *profile,
                            XbRdpProbeResult *probe,
                            XbRdpTlsMcsResult *tls_mcs,
                            XbRdpSession **session,
                            bool *tls_attempted,
                            bool *framebuffer_has_remote,
                            bool *framebuffer_dirty)
{
    if (profile == NULL || probe == NULL || tls_mcs == NULL || session == NULL) {
        return false;
    }

    if (*session != NULL) {
        XbRdp_SessionClose(*session);
        *session = NULL;
    }

    XbRdpProbeResult_Init(probe);
    prepare_tls_result(tls_mcs);
    if (tls_attempted != NULL) {
        *tls_attempted = false;
    }
    reset_remote_framebuffers(framebuffer_has_remote, framebuffer_dirty);

    debugMoveCursor(XBRDP_CONNECT_LOG_X, XBRDP_CONNECT_LOG_Y);
    debugPrint("RDP profile. %s\n", profile->name);
    debugPrint("RDP server.. %s:%d\n", profile->host, profile->port);

    XbRdp_NegotiationProbe(profile->host,
                           profile->port,
                           profile->username,
                           profile->negotiation_protocols,
                           XBRDP_CONNECT_TIMEOUT_MS,
                           XBRDP_IO_TIMEOUT_MS,
                           probe);
    log_probe_result(probe);

    if (probe->status != XBRDP_PROBE_OK ||
        probe->selected_protocol != XBRDP_PROTOCOL_SSL) {
        return false;
    }

    XbRdp_SessionOpen(profile->host,
                      profile->port,
                      profile->domain,
                      profile->username,
                      profile->password,
                      g_fb_width,
                      g_fb_height,
                      XBRDP_DESKTOP_DEPTH,
                      XBRDP_CONNECT_TIMEOUT_MS,
                      XBRDP_IO_TIMEOUT_MS,
                      session,
                      tls_mcs);
    if (tls_attempted != NULL) {
        *tls_attempted = true;
    }
    log_tls_mcs_result(tls_mcs);

    if (*session == NULL) {
        return false;
    }

    XbRdp_SessionSetFramebuffer(*session,
                                rdp_framebuffer,
                                g_fb_width,
                                g_fb_height);
    XbRdp_SessionRequestRefresh(*session, tls_mcs);
    return true;
}

int main(void)
{
    XbRdpProbeResult probe;
    XbRdpTlsMcsResult tls_mcs;
    XbRdpSession *session = NULL;
    XbRdpConnectionProfile profiles[XBRDP_PROFILE_MAX];
    int profile_count = 0;
    int selected_profile = 0;
    char menu_message[128] = "";
    XbRdpProfileEditor profile_editor;
    XbRdpAppState app_state = XBRDP_APP_PROFILE_MENU;
    bool tls_attempted = false;
    bool framebuffer_has_remote = false;
    bool framebuffer_dirty = false;
    unsigned int last_refresh_tick = 0;
    unsigned int last_planning_tick = 0;
    XbRdpProbeStatus last_planning_status = XBRDP_PROBE_OK;
    int pointer_x;
    int pointer_y;
    XbRdpOverlayMode overlay_mode = XBRDP_OVERLAY_MINIMAL;
    XbRdpUsbInputState usb_input;
    XbRdpPerfStats perf_stats;
    XbRdpOverlayCache overlay_cache;
    nx_net_parameters_t net_params;
    int net_status;

    profile_store_load(profiles,
                       XBRDP_PROFILE_MAX,
                       &profile_count,
                       menu_message,
                       sizeof(menu_message));
    memset(&profile_editor, 0, sizeof(profile_editor));
    memset(&overlay_cache, 0, sizeof(overlay_cache));
    g_video_profile_index = default_video_profile_index();
    select_video_mode();
    pointer_x = g_fb_width / 2;
    pointer_y = g_fb_height / 2;
    debug_flags = 0;

    memset(&net_params, 0, sizeof(net_params));
#if XBRDP_NET_USE_STATIC
    net_params.ipv4_mode = NX_NET_STATIC;
    net_params.ipv4_ip = XBRDP_NET_STATIC_IP;
    net_params.ipv4_gateway = XBRDP_NET_STATIC_GATEWAY;
    net_params.ipv4_netmask = XBRDP_NET_STATIC_MASK;
    net_params.ipv4_dns1 = XBRDP_NET_STATIC_DNS1;
    net_params.ipv4_dns2 = XBRDP_NET_STATIC_DNS2;
#else
    net_params.ipv4_mode = NX_NET_DHCP;
#endif
    net_status = nxNetInit(&net_params);
    XbRdpProbeResult_Init(&probe);
    prepare_tls_result(&tls_mcs);
    debugPrint("\nXbox RDP client planning shell\n");
    debugPrint("Net status.. %d\n", net_status);
    debugPrint("IP address.. %s\n", ip4addr_ntoa(netif_ip4_addr(g_pnetif)));
    debugPrint("RDP profile. %s\n", profiles[selected_profile].name);
    debugPrint("RDP server.. %s:%d\n",
               profiles[selected_profile].host,
               profiles[selected_profile].port);

    XbRdpUsbInput_Init(&usb_input);

    if (SDL_Init(SDL_INIT_VIDEO) != 0) {
        debugPrint("SDL_Init failed: %s\n", SDL_GetError());
        Sleep(5000);
        return 1;
    }

    SDL_Window *window = NULL;
    SDL_Renderer *renderer = NULL;
    SDL_Texture *texture = NULL;
    if (!recreate_video_resources(&window, &renderer, &texture, &overlay_cache)) {
        debugPrint("SDL video setup failed: %s\n", SDL_GetError());
        Sleep(5000);
        return 1;
    }
    perf_stats_init(&perf_stats, SDL_GetTicks());
    last_refresh_tick = SDL_GetTicks();
    unsigned int frame = 0;
    unsigned int last_input_tick = 0;
    int last_render_pointer_x = -1;
    int last_render_pointer_y = -1;
    int last_render_pointer_update_count = -1;
    XbRdpOverlayMode last_render_overlay_mode = XBRDP_OVERLAY_HIDDEN;
    unsigned int last_direct_overlay_tick = 0;
    XbRdpDirectCursorState direct_cursor;
    memset(&direct_cursor, 0, sizeof(direct_cursor));
    while (1) {
        unsigned int tick = SDL_GetTicks();
        bool force_full_upload = false;
        bool texture_changed = false;
        bool texture_needs_fallback_upload = false;
        bool pointer_changed = false;
        bool overlay_changed = false;
        bool should_render = false;
        bool direct_candidate = false;
        bool local_direct_candidate = false;
        bool connect_requested = false;
        bool save_requested = false;
        bool reload_requested = false;
        bool video_requested = false;
        bool edit_requested = false;
        bool new_requested = false;
        bool delete_requested = false;
        bool help_requested = false;
        bool cancel_edit_requested = false;
        int menu_move_delta = 0;
        int controller_speed_before;
        XbRdpOverlayMode render_overlay_mode;
        XbRdpDirtyRect upload_rect;
        XbRdpDirtyRectList upload_rects;
        SDL_Event e;
        XbRdpTlsStatus session_disconnect_status = XBRDP_TLS_OK;
        int input_count_before = tls_mcs.input_event_count;
        dirty_rect_reset(&upload_rect);
        dirty_rect_list_reset(&upload_rects);
        while (SDL_PollEvent(&e)) {
            if ((e.type == SDL_KEYDOWN || e.type == SDL_KEYUP) &&
                is_local_key(e.key.keysym.scancode)) {
                if (e.type == SDL_KEYDOWN && e.key.repeat == 0) {
                    if (e.key.keysym.scancode == SDL_SCANCODE_F7) {
                        video_requested = true;
                    } else {
                        bool render_fast_before = g_direct_remote_fast_copy;
                        handle_local_keydown(e.key.keysym.scancode,
                                             &overlay_mode,
                                             &usb_input,
                                             tick);
                        if (g_direct_remote_fast_copy != render_fast_before) {
                            snprintf(menu_message,
                                     sizeof(menu_message),
                                     "Render copy mode: %s",
                                     render_copy_mode_name());
                            last_planning_tick = 0;
                            last_direct_overlay_tick = 0;
                            overlay_cache.valid = false;
                        }
                        last_planning_tick = 0;
                    }
                }
                continue;
            }
            if (app_state == XBRDP_APP_PROFILE_EDIT &&
                handle_editor_event(&e,
                                    &profile_editor,
                                    &save_requested,
                                    &cancel_edit_requested)) {
                last_planning_tick = 0;
                continue;
            }
            if (app_state != XBRDP_APP_SESSION &&
                app_state != XBRDP_APP_PROFILE_EDIT) {
                XbRdpAppState old_app_state = app_state;
                if (handle_menu_event(&e,
                                      &app_state,
                                      &connect_requested,
                                      &menu_move_delta,
                                      &save_requested,
                                      &reload_requested,
                                      &video_requested,
                                      &edit_requested,
                                      &new_requested,
                                      &delete_requested,
                                      &help_requested)) {
                    if ((old_app_state == XBRDP_APP_DISCONNECTED ||
                         old_app_state == XBRDP_APP_HELP) &&
                        app_state == XBRDP_APP_PROFILE_MENU) {
                        menu_message[0] = '\0';
                        reset_remote_framebuffers(&framebuffer_has_remote, &framebuffer_dirty);
                        reset_render_tracking(&last_render_pointer_x,
                                              &last_render_pointer_y,
                                              &last_render_pointer_update_count,
                                              &last_render_overlay_mode,
                                              &last_direct_overlay_tick,
                                              &direct_cursor,
                                              &overlay_cache);
                    }
                    last_planning_tick = 0;
                    continue;
                }
            }
            if (app_state == XBRDP_APP_SESSION &&
                session_disconnect_status == XBRDP_TLS_OK) {
                XbRdpTlsStatus input_status =
                    handle_input_event(&e, session, &tls_mcs, &pointer_x, &pointer_y);
                if (session_status_should_disconnect(input_status)) {
                    session_disconnect_status = input_status;
                }
            }
        }
        if (app_state == XBRDP_APP_SESSION &&
            session_status_should_disconnect(session_disconnect_status)) {
            disconnect_active_session(&session,
                                      &app_state,
                                      session_disconnect_status,
                                      &tls_mcs,
                                      menu_message,
                                      sizeof(menu_message),
                                      &framebuffer_has_remote,
                                      &framebuffer_dirty,
                                      &last_render_pointer_x,
                                      &last_render_pointer_y,
                                      &last_render_pointer_update_count,
                                      &last_render_overlay_mode,
                                      &last_direct_overlay_tick,
                                      &direct_cursor,
                                      &overlay_cache);
            last_planning_tick = 0;
            continue;
        }
        controller_speed_before = XbRdpUsbInput_ControllerSpeedPercent(&usb_input);
        XbRdpUsbInput_Poll(&usb_input,
                           session,
                           &tls_mcs,
                           &pointer_x,
                           &pointer_y,
                           g_fb_width,
                           g_fb_height,
                           frame);
        if (app_state != XBRDP_APP_SESSION &&
            XbRdpUsbInput_ControllerSpeedPercent(&usb_input) != controller_speed_before) {
            snprintf(menu_message,
                     sizeof(menu_message),
                     "Controller speed %d%%",
                     XbRdpUsbInput_ControllerSpeedPercent(&usb_input));
            last_planning_tick = 0;
        }
        if (app_state == XBRDP_APP_SESSION &&
            session_status_should_disconnect(tls_mcs.status)) {
            disconnect_active_session(&session,
                                      &app_state,
                                      tls_mcs.status,
                                      &tls_mcs,
                                      menu_message,
                                      sizeof(menu_message),
                                      &framebuffer_has_remote,
                                      &framebuffer_dirty,
                                      &last_render_pointer_x,
                                      &last_render_pointer_y,
                                      &last_render_pointer_update_count,
                                      &last_render_overlay_mode,
                                      &last_direct_overlay_tick,
                                      &direct_cursor,
                                      &overlay_cache);
            last_planning_tick = 0;
            continue;
        }
        if (XbRdpUsbInput_TakeOverlayToggle(&usb_input)) {
            cycle_overlay_mode(&overlay_mode);
        }
        if (XbRdpUsbInput_TakeRenderToggle(&usb_input)) {
            toggle_render_copy_mode(tick);
            snprintf(menu_message,
                     sizeof(menu_message),
                     "Render copy mode: %s",
                     render_copy_mode_name());
            last_planning_tick = 0;
            last_direct_overlay_tick = 0;
            overlay_cache.valid = false;
        }
        if (XbRdpUsbInput_TakeVideoToggle(&usb_input)) {
            video_requested = true;
        }
        {
            bool usb_accept = XbRdpUsbInput_TakeMenuAccept(&usb_input);
            bool usb_back = XbRdpUsbInput_TakeMenuBack(&usb_input);
            int usb_move = XbRdpUsbInput_TakeMenuMove(&usb_input);
            bool usb_save = XbRdpUsbInput_TakeMenuSave(&usb_input);
            bool usb_reload = XbRdpUsbInput_TakeMenuReload(&usb_input);
            bool usb_edit = XbRdpUsbInput_TakeMenuEdit(&usb_input);
            bool usb_new = XbRdpUsbInput_TakeMenuNew(&usb_input);
            bool usb_delete = XbRdpUsbInput_TakeMenuDelete(&usb_input);
            bool usb_help = XbRdpUsbInput_TakeMenuHelp(&usb_input);
            bool usb_backspace = XbRdpUsbInput_TakeMenuBackspace(&usb_input);
            bool usb_tab = XbRdpUsbInput_TakeMenuTab(&usb_input);
            bool usb_reverse_tab = XbRdpUsbInput_TakeMenuReverseTab(&usb_input);
            bool usb_home = XbRdpUsbInput_TakeMenuHome(&usb_input);
            bool usb_end = XbRdpUsbInput_TakeMenuEnd(&usb_input);
            int usb_mouse_x = 0;
            int usb_mouse_y = 0;
            bool usb_left_click =
                XbRdpUsbInput_TakeMenuMouseLeft(&usb_input, &usb_mouse_x, &usb_mouse_y);
            bool usb_right_click =
                XbRdpUsbInput_TakeMenuMouseRight(&usb_input, &usb_mouse_x, &usb_mouse_y);
            char usb_text[XBRDP_USB_TEXT_MAX];
            XbRdpUsbInput_TakeMenuText(&usb_input, usb_text, sizeof(usb_text));
            if (app_state != XBRDP_APP_SESSION) {
                save_requested = save_requested || usb_save;
                reload_requested = reload_requested || usb_reload;
                if (app_state == XBRDP_APP_PROFILE_EDIT) {
                    if (usb_move != 0) {
                        profile_editor_move_field(&profile_editor, usb_move);
                        last_planning_tick = 0;
                    }
                    if (usb_reverse_tab) {
                        profile_editor_move_field(&profile_editor, -1);
                        last_planning_tick = 0;
                    }
                    if (usb_tab || (usb_accept && usb_text[0] == '\0')) {
                        profile_editor_move_field(&profile_editor, 1);
                        last_planning_tick = 0;
                    }
                    if (usb_home) {
                        profile_editor_set_field(&profile_editor, 0);
                        last_planning_tick = 0;
                    }
                    if (usb_end) {
                        profile_editor_set_field(&profile_editor, XBRDP_EDIT_FIELD_COUNT - 1);
                        last_planning_tick = 0;
                    }
                    if (usb_back || usb_delete) {
                        cancel_edit_requested = usb_back ? true : cancel_edit_requested;
                        if (usb_delete) {
                            profile_editor_clear_field(&profile_editor);
                            last_planning_tick = 0;
                        }
                    }
                    if (usb_backspace) {
                        profile_editor_backspace(&profile_editor);
                        last_planning_tick = 0;
                    }
                    if (usb_text[0] != '\0') {
                        profile_editor_append_text(&profile_editor, usb_text);
                        last_planning_tick = 0;
                    }
                    if (usb_left_click) {
                        int field = edit_field_at_pointer(usb_mouse_y);
                        if (field >= 0) {
                            profile_editor.field = field;
                        } else if (local_pointer_hit(usb_mouse_x, usb_mouse_y, 72, 400, 148, 24)) {
                            save_requested = true;
                        } else if (local_pointer_hit(usb_mouse_x, usb_mouse_y, 232, 400, 148, 24)) {
                            cancel_edit_requested = true;
                        }
                        last_planning_tick = 0;
                    }
                    if (usb_right_click) {
                        cancel_edit_requested = true;
                        last_planning_tick = 0;
                    }
                } else if (app_state == XBRDP_APP_HELP) {
                    if (usb_accept || usb_back || usb_help || usb_left_click || usb_right_click) {
                        app_state = XBRDP_APP_PROFILE_MENU;
                        menu_message[0] = '\0';
                        last_planning_tick = 0;
                    }
                } else {
                    menu_move_delta += usb_move;
                    edit_requested = edit_requested || usb_edit;
                    new_requested = new_requested || usb_new;
                    delete_requested = delete_requested || usb_delete;
                    help_requested = help_requested || usb_help;
                    if (usb_accept &&
                        (app_state == XBRDP_APP_PROFILE_MENU ||
                         app_state == XBRDP_APP_DISCONNECTED)) {
                        connect_requested = true;
                    }
                    if (usb_back && app_state == XBRDP_APP_DISCONNECTED) {
                        app_state = XBRDP_APP_PROFILE_MENU;
                        menu_message[0] = '\0';
                        reset_remote_framebuffers(&framebuffer_has_remote, &framebuffer_dirty);
                        reset_render_tracking(&last_render_pointer_x,
                                              &last_render_pointer_y,
                                              &last_render_pointer_update_count,
                                              &last_render_overlay_mode,
                                              &last_direct_overlay_tick,
                                              &direct_cursor,
                                              &overlay_cache);
                        last_planning_tick = 0;
                    }
                    if (usb_left_click &&
                        (app_state == XBRDP_APP_PROFILE_MENU ||
                         app_state == XBRDP_APP_DISCONNECTED)) {
                        if (app_state == XBRDP_APP_PROFILE_MENU) {
                            int clicked_profile =
                                profile_index_at_pointer(usb_mouse_y,
                                                         selected_profile,
                                                         profile_count);
                            if (clicked_profile >= 0) {
                                selected_profile = clicked_profile;
                                last_planning_tick = 0;
                            }
                        }
                        if (local_pointer_hit(usb_mouse_x, usb_mouse_y, 72, 400, 148, 24)) {
                            connect_requested = true;
                        } else if (app_state == XBRDP_APP_PROFILE_MENU &&
                                   local_pointer_hit(usb_mouse_x,
                                                     usb_mouse_y,
                                                     232,
                                                     400,
                                                     148,
                                                     24)) {
                            edit_requested = true;
                        } else if (app_state == XBRDP_APP_PROFILE_MENU &&
                                   local_pointer_hit(usb_mouse_x,
                                                     usb_mouse_y,
                                                     392,
                                                     400,
                                                     148,
                                                     24)) {
                            help_requested = true;
                        }
                    }
                    if (usb_right_click && app_state == XBRDP_APP_DISCONNECTED) {
                        app_state = XBRDP_APP_PROFILE_MENU;
                        menu_message[0] = '\0';
                        reset_remote_framebuffers(&framebuffer_has_remote, &framebuffer_dirty);
                        reset_render_tracking(&last_render_pointer_x,
                                              &last_render_pointer_y,
                                              &last_render_pointer_update_count,
                                              &last_render_overlay_mode,
                                              &last_direct_overlay_tick,
                                              &direct_cursor,
                                              &overlay_cache);
                        last_planning_tick = 0;
                    }
                }
            }
        }

        if (video_requested) {
            if (app_state == XBRDP_APP_PROFILE_MENU ||
                app_state == XBRDP_APP_DISCONNECTED ||
                app_state == XBRDP_APP_HELP) {
                cycle_video_profile();
                if (recreate_video_resources(&window, &renderer, &texture, &overlay_cache)) {
                    pointer_x = g_fb_width / 2;
                    pointer_y = g_fb_height / 2;
                    reset_remote_framebuffers(&framebuffer_has_remote, &framebuffer_dirty);
                    reset_render_tracking(&last_render_pointer_x,
                                          &last_render_pointer_y,
                                          &last_render_pointer_update_count,
                                          &last_render_overlay_mode,
                                          &last_direct_overlay_tick,
                                          &direct_cursor,
                                          &overlay_cache);
                    snprintf(menu_message,
                             sizeof(menu_message),
                             "Video mode: %s %dx%d",
                             video_profile_name(),
                             g_fb_width,
                             g_fb_height);
                } else {
                    snprintf(menu_message,
                             sizeof(menu_message),
                             "Video mode failed: %s",
                             SDL_GetError());
                }
            } else if (app_state == XBRDP_APP_SESSION ||
                       app_state == XBRDP_APP_CONNECTING) {
                snprintf(menu_message,
                         sizeof(menu_message),
                         "Video mode changes before connecting");
            } else {
                snprintf(menu_message,
                         sizeof(menu_message),
                         "Finish editing before changing video mode");
            }
            last_planning_tick = 0;
            continue;
        }

        if (app_state == XBRDP_APP_PROFILE_MENU && menu_move_delta != 0) {
            profile_move_selection(&selected_profile, profile_count, menu_move_delta);
            last_planning_tick = 0;
        }

        if (app_state == XBRDP_APP_PROFILE_MENU && edit_requested && profile_count > 0) {
            profile_editor_begin(&profile_editor,
                                 &profiles[selected_profile],
                                 selected_profile,
                                 false);
            app_state = XBRDP_APP_PROFILE_EDIT;
            snprintf(menu_message, sizeof(menu_message), "Editing profile");
            last_planning_tick = 0;
        }

        if (app_state == XBRDP_APP_PROFILE_MENU && new_requested) {
            profile_editor_begin(&profile_editor, NULL, -1, true);
            app_state = XBRDP_APP_PROFILE_EDIT;
            snprintf(menu_message, sizeof(menu_message), "New profile");
            last_planning_tick = 0;
        }

        if (app_state == XBRDP_APP_PROFILE_MENU && delete_requested) {
            if (profile_delete_selected(profiles, &profile_count, &selected_profile)) {
                if (profile_store_save_path(XBRDP_PROFILE_PATH, profiles, profile_count)) {
                    snprintf(menu_message, sizeof(menu_message), "Deleted and saved");
                } else {
                    snprintf(menu_message, sizeof(menu_message), "Deleted; save failed");
                }
            } else {
                snprintf(menu_message, sizeof(menu_message), "Delete failed");
            }
            last_planning_tick = 0;
        }

        if (app_state == XBRDP_APP_PROFILE_MENU && help_requested) {
            app_state = XBRDP_APP_HELP;
            snprintf(menu_message, sizeof(menu_message), "Help");
            last_planning_tick = 0;
        }

        if (app_state == XBRDP_APP_PROFILE_EDIT && cancel_edit_requested) {
            app_state = XBRDP_APP_PROFILE_MENU;
            snprintf(menu_message, sizeof(menu_message), "Edit cancelled");
            last_planning_tick = 0;
        }

        if (app_state == XBRDP_APP_PROFILE_EDIT && save_requested) {
            if (profile_editor_commit(&profile_editor,
                                      profiles,
                                      XBRDP_PROFILE_MAX,
                                      &profile_count,
                                      &selected_profile,
                                      menu_message,
                                      sizeof(menu_message))) {
                if (profile_store_save_path(XBRDP_PROFILE_PATH, profiles, profile_count)) {
                    snprintf(menu_message, sizeof(menu_message), "Profile saved to E:");
                } else {
                    snprintf(menu_message, sizeof(menu_message), "Saved; file write failed");
                }
                app_state = XBRDP_APP_PROFILE_MENU;
            }
            save_requested = false;
            last_planning_tick = 0;
        }

        if (app_state == XBRDP_APP_PROFILE_MENU && save_requested) {
            if (profile_store_save_path(XBRDP_PROFILE_PATH, profiles, profile_count)) {
                snprintf(menu_message, sizeof(menu_message), "Saved profiles to E:");
            } else {
                snprintf(menu_message, sizeof(menu_message), "Save failed: E:");
            }
            last_planning_tick = 0;
        }

        if (app_state == XBRDP_APP_PROFILE_MENU && reload_requested) {
            int loaded_count = 0;
            char loaded_message[sizeof(menu_message)];
            if (profile_store_load(profiles,
                                   XBRDP_PROFILE_MAX,
                                   &loaded_count,
                                   loaded_message,
                                   sizeof(loaded_message))) {
                profile_count = loaded_count;
                selected_profile = 0;
                profile_copy_text(menu_message, sizeof(menu_message), loaded_message);
            } else {
                profile_count = loaded_count;
                selected_profile = 0;
                profile_copy_text(menu_message, sizeof(menu_message), loaded_message);
            }
            last_planning_tick = 0;
        }
        if (tls_mcs.input_event_count != input_count_before) {
            last_input_tick = tick;
        }

        if (connect_requested && profile_count > 0) {
            app_state = XBRDP_APP_CONNECTING;
            snprintf(menu_message, sizeof(menu_message), "Connecting: probe TLS MCS");
            render_local_shell_now(renderer,
                                   texture,
                                   frame,
                                   probe.status,
                                   app_state,
                                   profiles,
                                   profile_count,
                                   selected_profile,
                                   &profile_editor,
                                   menu_message,
                                   net_status,
                                   &tls_mcs,
                                   tls_attempted,
                                   &usb_input);
            if (connect_profile(&profiles[selected_profile],
                                &probe,
                                &tls_mcs,
                                &session,
                                &tls_attempted,
                                &framebuffer_has_remote,
                                &framebuffer_dirty)) {
                app_state = XBRDP_APP_SESSION;
                last_refresh_tick = SDL_GetTicks();
                last_input_tick = 0;
                reset_render_tracking(&last_render_pointer_x,
                                      &last_render_pointer_y,
                                      &last_render_pointer_update_count,
                                      &last_render_overlay_mode,
                                      &last_direct_overlay_tick,
                                      &direct_cursor,
                                      &overlay_cache);
                snprintf(menu_message, sizeof(menu_message), "Connected; waiting for desktop");
            } else {
                app_state = XBRDP_APP_DISCONNECTED;
                format_connect_failure(&probe,
                                       &tls_mcs,
                                       tls_attempted,
                                       menu_message,
                                       sizeof(menu_message));
                reset_remote_framebuffers(&framebuffer_has_remote, &framebuffer_dirty);
                reset_render_tracking(&last_render_pointer_x,
                                      &last_render_pointer_y,
                                      &last_render_pointer_update_count,
                                      &last_render_overlay_mode,
                                      &last_direct_overlay_tick,
                                      &direct_cursor,
                                      &overlay_cache);
            }
            last_planning_tick = 0;
            continue;
        } else if (connect_requested) {
            snprintf(menu_message, sizeof(menu_message), "No profile selected");
            last_planning_tick = 0;
        }

        if (app_state == XBRDP_APP_SESSION && session != NULL) {
            unsigned int read_frame_ms = 0;
            bool input_recent = last_input_tick != 0 &&
                                tick - last_input_tick <= XBRDP_INPUT_ACTIVE_MS;
            int read_budget_ms = input_recent ?
                                     XBRDP_READ_BUDGET_ACTIVE_MS :
                                     XBRDP_READ_BUDGET_MS;
            perf_stats_note_read_budget(&perf_stats, read_budget_ms);
            for (int read_index = 0; read_index < XBRDP_READS_PER_FRAME; ++read_index) {
                unsigned int read_start = SDL_GetTicks();
                XbRdpTlsStatus read_status = XbRdp_SessionReadNext(session, 0, &tls_mcs);
                unsigned int read_elapsed = SDL_GetTicks() - read_start;
                read_frame_ms += read_elapsed;
                perf_stats_note_read(&perf_stats, &tls_mcs, read_status, read_elapsed);
                perf_stats_note_packet(&perf_stats, &tls_mcs, read_status);
                if (read_status == XBRDP_TLS_OK &&
                    tls_mcs.server_response.kind == XBRDP_SERVER_PDU_UPDATE &&
                    tls_mcs.server_response.bitmap_uncompressed_count > 0) {
                    if (!framebuffer_has_remote) {
                        force_full_upload = true;
                    }
                    framebuffer_has_remote = true;
                    framebuffer_dirty = true;
                    dirty_rect_add_pdu(&upload_rect, &tls_mcs.server_response);
                    dirty_rect_list_add_pdu(&upload_rects, &tls_mcs.server_response);
                } else if (read_status == XBRDP_TLS_READ_TIMEOUT) {
                    break;
                } else if (read_status != XBRDP_TLS_OK) {
                    disconnect_active_session(&session,
                                              &app_state,
                                              read_status,
                                              &tls_mcs,
                                              menu_message,
                                              sizeof(menu_message),
                                              &framebuffer_has_remote,
                                              &framebuffer_dirty,
                                              &last_render_pointer_x,
                                              &last_render_pointer_y,
                                              &last_render_pointer_update_count,
                                              &last_render_overlay_mode,
                                              &last_direct_overlay_tick,
                                              &direct_cursor,
                                              &overlay_cache);
                    last_planning_tick = 0;
                    break;
                }
                if (read_frame_ms >= (unsigned int)read_budget_ms) {
                    if (read_index + 1 < XBRDP_READS_PER_FRAME) {
                        perf_stats_note_read_budget_break(&perf_stats);
                    }
                    break;
                }
            }

            if (session != NULL &&
                !framebuffer_has_remote &&
                tick - last_refresh_tick >= XBRDP_REMOTE_REFRESH_MS) {
                XbRdpTlsStatus refresh_status = XbRdp_SessionRequestRefresh(session, &tls_mcs);
                if (session_status_should_disconnect(refresh_status)) {
                    disconnect_active_session(&session,
                                              &app_state,
                                              refresh_status,
                                              &tls_mcs,
                                              menu_message,
                                              sizeof(menu_message),
                                              &framebuffer_has_remote,
                                              &framebuffer_dirty,
                                              &last_render_pointer_x,
                                              &last_render_pointer_y,
                                              &last_render_pointer_update_count,
                                              &last_render_overlay_mode,
                                              &last_direct_overlay_tick,
                                              &direct_cursor,
                                              &overlay_cache);
                    last_planning_tick = 0;
                } else {
                    last_refresh_tick = tick;
                }
            }
        }
        perf_stats_sample(&perf_stats, &tls_mcs, tick);
        direct_candidate = framebuffer_has_remote && direct_present_supported();
        local_direct_candidate = !framebuffer_has_remote && direct_present_supported();

        if (framebuffer_has_remote && framebuffer_dirty) {
            if (direct_candidate) {
                texture_needs_fallback_upload = true;
                texture_changed = true;
            } else {
                texture_changed = upload_framebuffer_texture(texture,
                                                             &upload_rect,
                                                             force_full_upload,
                                                             &perf_stats);
            }
            framebuffer_dirty = false;
        } else if (!framebuffer_has_remote) {
            bool planning_refresh = last_planning_tick == 0 ||
                                    tick - last_planning_tick >= XBRDP_PLANNING_REFRESH_MS ||
                                    probe.status != last_planning_status;
            if (planning_refresh) {
                fill_planning_texture(texture,
                                      g_fb_width,
                                      g_fb_height,
                                      frame,
                                      probe.status,
                                      app_state,
                                      profiles,
                                      profile_count,
                                      selected_profile,
                                      &profile_editor,
                                      menu_message,
                                      net_status,
                                      &tls_mcs,
                                      tls_attempted,
                                      &usb_input);
                texture_changed = true;
                last_planning_tick = tick;
                last_planning_status = probe.status;
            }
        }
        ++frame;

        pointer_changed = pointer_x != last_render_pointer_x ||
                          pointer_y != last_render_pointer_y ||
                          tls_mcs.pointer_update_count != last_render_pointer_update_count;
        render_overlay_mode = effective_overlay_mode(framebuffer_has_remote, overlay_mode, tick);
        if (direct_candidate) {
            overlay_changed = render_overlay_mode != last_render_overlay_mode ||
                              (render_overlay_mode != XBRDP_OVERLAY_HIDDEN &&
                               tick - last_direct_overlay_tick >= XBRDP_OVERLAY_REFRESH_MS);
        } else {
            overlay_changed = render_overlay_mode != last_render_overlay_mode ||
                              overlay_needs_render(&overlay_cache, render_overlay_mode, tick);
        }
        should_render = texture_changed || pointer_changed || overlay_changed;

        if (local_direct_candidate &&
            (texture_changed || pointer_changed) &&
            !overlay_changed &&
            last_planning_tick != 0) {
            int local_video_rect_count = 0;
            unsigned int direct_start = SDL_GetTicks();
            perf_stats_note_direct_attempt(&perf_stats);
            if (direct_present_local_ui(texture_changed,
                                        pointer_changed,
                                        pointer_x,
                                        pointer_y,
                                        &direct_cursor,
                                        &local_video_rect_count)) {
                unsigned int direct_elapsed = SDL_GetTicks() - direct_start;
                perf_stats_note_render(&perf_stats, direct_elapsed, 0, direct_elapsed);
                perf_stats_note_direct_present(&perf_stats,
                                               direct_elapsed,
                                               local_video_rect_count);
                last_render_pointer_x = pointer_x;
                last_render_pointer_y = pointer_y;
                last_render_pointer_update_count = tls_mcs.pointer_update_count;
                last_render_overlay_mode = render_overlay_mode;
                continue;
            }
            perf_stats_note_direct_fail(&perf_stats, 10);
            direct_cursor.valid = false;
        }

        if (!should_render) {
            perf_stats_note_render_skip(&perf_stats);
            if (direct_candidate) {
                perf_stats_note_direct_idle_skip(&perf_stats);
            }
            SDL_Delay(XBRDP_IDLE_RENDER_DELAY_MS);
            continue;
        }

        if (direct_candidate) {
            bool full_direct = force_full_upload ||
                               last_render_overlay_mode != render_overlay_mode;
            int direct_fail_reason = 0;
            unsigned int direct_overlay_elapsed = 0;
            int direct_video_rect_count = 0;
            unsigned int direct_start = SDL_GetTicks();
            perf_stats_note_direct_attempt(&perf_stats);
            if (direct_present_frame(&upload_rects,
                                     &upload_rect,
                                     full_direct,
                                     pointer_changed,
                                     overlay_changed,
                                     render_overlay_mode,
                                     &probe,
                                     &tls_mcs,
                                     tls_attempted,
                                     net_status,
                                     &usb_input,
                                     &perf_stats,
                                     tls_mcs.active_pointer,
                                     pointer_x,
                                     pointer_y,
                                     &direct_cursor,
                                     &direct_fail_reason,
                                     &direct_overlay_elapsed,
                                     &direct_video_rect_count)) {
                unsigned int direct_elapsed = SDL_GetTicks() - direct_start;
                perf_stats_note_render(&perf_stats,
                                       direct_elapsed,
                                       direct_overlay_elapsed,
                                       direct_elapsed);
                perf_stats_note_direct_present(&perf_stats,
                                               direct_elapsed,
                                               direct_video_rect_count);
                last_render_pointer_x = pointer_x;
                last_render_pointer_y = pointer_y;
                last_render_pointer_update_count = tls_mcs.pointer_update_count;
                last_render_overlay_mode = render_overlay_mode;
                if (render_overlay_mode != XBRDP_OVERLAY_HIDDEN) {
                    last_direct_overlay_tick = tick;
                }
                SDL_Delay(16);
                continue;
            }
            perf_stats_note_direct_fail(&perf_stats, direct_fail_reason);
            if (texture_needs_fallback_upload) {
                texture_changed = upload_framebuffer_texture(texture,
                                                             &upload_rect,
                                                             force_full_upload,
                                                             &perf_stats);
            } else if (framebuffer_has_remote) {
                texture_changed = upload_framebuffer_texture(texture,
                                                             NULL,
                                                             true,
                                                             &perf_stats);
            }
        } else {
            direct_cursor.valid = false;
        }

        unsigned int render_start = SDL_GetTicks();
        unsigned int overlay_elapsed = 0;
        unsigned int present_elapsed = 0;
        SDL_RenderClear(renderer);
        SDL_Rect dst = { 0, 0, g_display_width, g_display_height };
        SDL_RenderCopy(renderer, texture, NULL, &dst);
        unsigned int overlay_start = SDL_GetTicks();
        draw_overlay(renderer,
                     &overlay_cache,
                     render_overlay_mode,
                     &probe,
                     &tls_mcs,
                     tls_attempted,
                     net_status,
                     &usb_input,
                     &perf_stats,
                     tick);
        overlay_elapsed = SDL_GetTicks() - overlay_start;
        if (!draw_server_cursor(renderer, tls_mcs.active_pointer, pointer_x, pointer_y)) {
            draw_local_cursor(renderer, pointer_x, pointer_y);
        }
        unsigned int present_start = SDL_GetTicks();
        SDL_RenderPresent(renderer);
        present_elapsed = SDL_GetTicks() - present_start;
        perf_stats_note_render(&perf_stats,
                               SDL_GetTicks() - render_start,
                               overlay_elapsed,
                               present_elapsed);
        last_render_pointer_x = pointer_x;
        last_render_pointer_y = pointer_y;
        last_render_pointer_update_count = tls_mcs.pointer_update_count;
        last_render_overlay_mode = render_overlay_mode;
        SDL_Delay(16);
    }

    return 0;
}
