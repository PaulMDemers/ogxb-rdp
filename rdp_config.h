#ifndef XBRDP_CONFIG_H
#define XBRDP_CONFIG_H

#define XBRDP_IPV4(a, b, c, d) \
    (((uint32_t)(a) << 0) | ((uint32_t)(b) << 8) | ((uint32_t)(c) << 16) | ((uint32_t)(d) << 24))

#if defined(__has_include)
#if __has_include("rdp_config_local.h")
#include "rdp_config_local.h"
#endif
#endif

/*
 * Phase-2 negotiation probe defaults. Override these from the Makefile or a
 * local config header when testing against a real lab server.
 */
#ifndef XBRDP_SERVER_HOST
#define XBRDP_SERVER_HOST "192.168.1.100"
#endif

#ifndef XBRDP_SERVER_PORT
#define XBRDP_SERVER_PORT 3389
#endif

#ifndef XBRDP_USERNAME
#define XBRDP_USERNAME "xbox"
#endif

#ifndef XBRDP_PASSWORD
#define XBRDP_PASSWORD ""
#endif

#ifndef XBRDP_DOMAIN
#define XBRDP_DOMAIN ""
#endif

#define XBRDP_VIDEO_PROFILE_480P 0
#define XBRDP_VIDEO_PROFILE_720P 1
#define XBRDP_VIDEO_PROFILE_1080I 2
#define XBRDP_VIDEO_PROFILE_480W 3
#define XBRDP_VIDEO_PROFILE_540P 4

#ifndef XBRDP_VIDEO_PROFILE
#define XBRDP_VIDEO_PROFILE XBRDP_VIDEO_PROFILE_480P
#endif

#ifndef XBRDP_DISPLAY_WIDTH
#if XBRDP_VIDEO_PROFILE == XBRDP_VIDEO_PROFILE_720P || XBRDP_VIDEO_PROFILE == XBRDP_VIDEO_PROFILE_540P
#define XBRDP_DISPLAY_WIDTH 1280
#elif XBRDP_VIDEO_PROFILE == XBRDP_VIDEO_PROFILE_1080I
#define XBRDP_DISPLAY_WIDTH 1920
#elif XBRDP_VIDEO_PROFILE == XBRDP_VIDEO_PROFILE_480W
#define XBRDP_DISPLAY_WIDTH 720
#else
#define XBRDP_DISPLAY_WIDTH 640
#endif
#endif

#ifndef XBRDP_DISPLAY_HEIGHT
#if XBRDP_VIDEO_PROFILE == XBRDP_VIDEO_PROFILE_720P || XBRDP_VIDEO_PROFILE == XBRDP_VIDEO_PROFILE_540P
#define XBRDP_DISPLAY_HEIGHT 720
#elif XBRDP_VIDEO_PROFILE == XBRDP_VIDEO_PROFILE_1080I
#define XBRDP_DISPLAY_HEIGHT 1080
#else
#define XBRDP_DISPLAY_HEIGHT 480
#endif
#endif

#ifndef XBRDP_DESKTOP_WIDTH
#if XBRDP_VIDEO_PROFILE == XBRDP_VIDEO_PROFILE_540P
#define XBRDP_DESKTOP_WIDTH 960
#else
#define XBRDP_DESKTOP_WIDTH XBRDP_DISPLAY_WIDTH
#endif
#endif

#ifndef XBRDP_DESKTOP_HEIGHT
#if XBRDP_VIDEO_PROFILE == XBRDP_VIDEO_PROFILE_540P
#define XBRDP_DESKTOP_HEIGHT 540
#else
#define XBRDP_DESKTOP_HEIGHT XBRDP_DISPLAY_HEIGHT
#endif
#endif

#ifndef XBRDP_DESKTOP_DEPTH
#define XBRDP_DESKTOP_DEPTH 16
#endif

#ifndef XBRDP_READS_PER_FRAME
#define XBRDP_READS_PER_FRAME 4
#endif

#ifndef XBRDP_READ_BUDGET_MS
#define XBRDP_READ_BUDGET_MS 12
#endif

#ifndef XBRDP_READ_BUDGET_ACTIVE_MS
#define XBRDP_READ_BUDGET_ACTIVE_MS 8
#endif

#ifndef XBRDP_INPUT_ACTIVE_MS
#define XBRDP_INPUT_ACTIVE_MS 250
#endif

#ifndef XBRDP_OVERLAY_REFRESH_MS
#define XBRDP_OVERLAY_REFRESH_MS 1000
#endif

#ifndef XBRDP_IDLE_RENDER_DELAY_MS
#define XBRDP_IDLE_RENDER_DELAY_MS 8
#endif

#ifndef XBRDP_PLANNING_REFRESH_MS
#define XBRDP_PLANNING_REFRESH_MS 500
#endif

#ifndef XBRDP_REMOTE_REFRESH_MS
#define XBRDP_REMOTE_REFRESH_MS 1000
#endif

#ifndef XBRDP_DIRECT_REMOTE_FAST_COPY
#define XBRDP_DIRECT_REMOTE_FAST_COPY 0
#endif

#ifndef XBRDP_PERFORMANCE_FLAGS
#define XBRDP_PERFORMANCE_FLAGS 0x0000006Fu
#endif

#ifndef XBRDP_NET_STATIC_IP
#define XBRDP_NET_STATIC_IP 0u
#endif

#ifndef XBRDP_NET_USE_STATIC
#define XBRDP_NET_USE_STATIC 0
#endif

#ifndef XBRDP_NET_STATIC_GATEWAY
#define XBRDP_NET_STATIC_GATEWAY 0u
#endif

#ifndef XBRDP_NET_STATIC_MASK
#define XBRDP_NET_STATIC_MASK 0u
#endif

#ifndef XBRDP_NET_STATIC_DNS1
#define XBRDP_NET_STATIC_DNS1 0u
#endif

#ifndef XBRDP_NET_STATIC_DNS2
#define XBRDP_NET_STATIC_DNS2 0u
#endif

/*
 * RDP negotiation protocol mask:
 *   0x00000000 = Standard RDP security
 *   0x00000001 = TLS
 *   0x00000002 = CredSSP / NLA
 *   0x00000008 = CredSSP early user auth
 *
 * Keep the default at raw RDP for the first lab-server bring-up. Modern Windows
 * hosts will usually refuse this unless NLA/security policy is relaxed.
 */
#ifndef XBRDP_NEGOTIATION_PROTOCOLS
#define XBRDP_NEGOTIATION_PROTOCOLS 0x00000000u
#endif

#ifndef XBRDP_CONNECT_TIMEOUT_MS
#define XBRDP_CONNECT_TIMEOUT_MS 5000
#endif

#ifndef XBRDP_IO_TIMEOUT_MS
#define XBRDP_IO_TIMEOUT_MS 5000
#endif

#endif
