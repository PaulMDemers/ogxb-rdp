XBRDP_PROFILE ?= 480p
XBRDP_BUILD_REV ?= $(shell git rev-parse --short HEAD 2>/dev/null || echo local)

ifeq ($(XBRDP_PROFILE),720p)
XBE_TITLE = xbrdp_client_720p
CFLAGS += -DXBRDP_VIDEO_PROFILE=XBRDP_VIDEO_PROFILE_720P
else ifeq ($(XBRDP_PROFILE),480w)
XBE_TITLE = xbrdp_client_480w
CFLAGS += -DXBRDP_VIDEO_PROFILE=XBRDP_VIDEO_PROFILE_480W
else ifeq ($(XBRDP_PROFILE),540p)
XBE_TITLE = xbrdp_client_540p
CFLAGS += -DXBRDP_VIDEO_PROFILE=XBRDP_VIDEO_PROFILE_540P
else ifeq ($(XBRDP_PROFILE),1080i)
XBE_TITLE = xbrdp_client_1080i
CFLAGS += -DXBRDP_VIDEO_PROFILE=XBRDP_VIDEO_PROFILE_1080I
else
XBE_TITLE = xbrdp_client
endif

GEN_XISO = $(XBE_TITLE).iso
BEARSSL_DIR = $(CURDIR)/third_party/bearssl-0.6
BEARSSL_SRCS = $(shell find "$(BEARSSL_DIR)/src" -name '*.c')
BEARSSL_SRCS := $(filter-out %/hash/ghash_pclmul.c,$(BEARSSL_SRCS))
BEARSSL_SRCS := $(filter-out %/symcipher/aes_x86ni.c,$(BEARSSL_SRCS))
BEARSSL_SRCS := $(filter-out %/symcipher/aes_x86ni_cbcdec.c,$(BEARSSL_SRCS))
BEARSSL_SRCS := $(filter-out %/symcipher/aes_x86ni_cbcenc.c,$(BEARSSL_SRCS))
BEARSSL_SRCS := $(filter-out %/symcipher/aes_x86ni_ctr.c,$(BEARSSL_SRCS))
BEARSSL_SRCS := $(filter-out %/symcipher/aes_x86ni_ctrcbc.c,$(BEARSSL_SRCS))
BEARSSL_SRCS := $(filter-out %/symcipher/chacha20_sse2.c,$(BEARSSL_SRCS))
BEARSSL_SRCS := $(filter-out %/rand/sysrng.c,$(BEARSSL_SRCS))
SRCS = $(CURDIR)/main.c $(CURDIR)/rdp_input.c $(CURDIR)/usb_input.c $(CURDIR)/rdp_negotiation.c $(CURDIR)/rdp_mcs.c $(CURDIR)/rdp_pdu.c $(CURDIR)/rdp_tls.c $(CURDIR)/bearssl_xbox_port.c $(BEARSSL_SRCS)
NXDK_DIR ?= $(CURDIR)/../.nxdk
NXDK_SDL = y
NXDK_NET = y
NXDK_USB_ENABLE_HID = y
CFLAGS += -I$(CURDIR) -I$(BEARSSL_DIR)/inc -I$(BEARSSL_DIR)/src
CFLAGS += -DBR_AES_X86NI=0 -DBR_SSE2=0 -DBR_RDRAND=0
CFLAGS += -DXBRDP_BUILD_REV=\"$(XBRDP_BUILD_REV)\" -DXBRDP_BUILD_PROFILE=\"$(XBRDP_PROFILE)\"

LOCAL_HEADERS = $(CURDIR)/rdp_config.h $(CURDIR)/rdp_input.h $(CURDIR)/rdp_mcs.h \
	$(CURDIR)/rdp_negotiation.h $(CURDIR)/rdp_pdu.h $(CURDIR)/rdp_tls.h \
	$(CURDIR)/usb_input.h

$(CURDIR)/main.obj: $(LOCAL_HEADERS)
$(CURDIR)/rdp_input.obj: $(CURDIR)/rdp_config.h $(CURDIR)/rdp_input.h $(CURDIR)/rdp_tls.h
$(CURDIR)/usb_input.obj: $(CURDIR)/rdp_config.h $(CURDIR)/rdp_input.h $(CURDIR)/rdp_tls.h $(CURDIR)/usb_input.h
$(CURDIR)/rdp_negotiation.obj: $(CURDIR)/rdp_config.h $(CURDIR)/rdp_mcs.h $(CURDIR)/rdp_negotiation.h
$(CURDIR)/rdp_mcs.obj: $(CURDIR)/rdp_mcs.h
$(CURDIR)/rdp_pdu.obj: $(CURDIR)/rdp_config.h $(CURDIR)/rdp_mcs.h $(CURDIR)/rdp_pdu.h
$(CURDIR)/rdp_tls.obj: $(LOCAL_HEADERS)

include $(NXDK_DIR)/Makefile

.PHONY: profile-clean copy-profile-xbe iso-480p iso-480w iso-540p iso-720p iso-1080i

profile-clean:
	rm -f $(CURDIR)/*.obj $(CURDIR)/main.exe $(CURDIR)/bin/default.xbe

copy-profile-xbe:
	cp $(CURDIR)/bin/default.xbe $(CURDIR)/bin/$(XBE_TITLE).xbe

iso-480p:
	rm -f $(CURDIR)/xbrdp_client.iso
	$(MAKE) profile-clean
	$(MAKE) XBRDP_PROFILE=480p all
	$(MAKE) XBRDP_PROFILE=480p copy-profile-xbe

iso-720p:
	rm -f $(CURDIR)/xbrdp_client_720p.iso
	$(MAKE) profile-clean
	$(MAKE) XBRDP_PROFILE=720p all
	$(MAKE) XBRDP_PROFILE=720p copy-profile-xbe

iso-480w:
	rm -f $(CURDIR)/xbrdp_client_480w.iso
	$(MAKE) profile-clean
	$(MAKE) XBRDP_PROFILE=480w all
	$(MAKE) XBRDP_PROFILE=480w copy-profile-xbe

iso-540p:
	rm -f $(CURDIR)/xbrdp_client_540p.iso
	$(MAKE) profile-clean
	$(MAKE) XBRDP_PROFILE=540p all
	$(MAKE) XBRDP_PROFILE=540p copy-profile-xbe

iso-1080i:
	rm -f $(CURDIR)/xbrdp_client_1080i.iso
	$(MAKE) profile-clean
	$(MAKE) XBRDP_PROFILE=1080i all
	$(MAKE) XBRDP_PROFILE=1080i copy-profile-xbe
