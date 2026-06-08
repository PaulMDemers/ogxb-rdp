#include <stdint.h>
#include <stdio.h>

#include "../rdp_mcs.h"
#include "../rdp_negotiation.h"

int main(void)
{
    uint8_t packet[1024];
    int len = XbRdp_BuildMcsConnectInitial(packet,
                                           sizeof(packet),
                                           XBRDP_MCS_DEFAULT_WIDTH,
                                           XBRDP_MCS_DEFAULT_HEIGHT,
                                           XBRDP_MCS_DEFAULT_DEPTH,
                                           XBRDP_PROTOCOL_SSL,
                                           "XBOXRDP");
    if (len <= 0) {
        return 1;
    }

    for (int i = 0; i < len; ++i) {
        printf("%02x", packet[i]);
    }
    printf("\n");
    return 0;
}
