/*
 * winds_cam_udp.c  -  WiNDS Lab: send EKH05 camera JPEGs to the gateway over UDP
 *
 * Application-layer protocol (one JPEG frame = N UDP datagrams):
 *
 *   offset size  field
 *   0      4     magic      "WCAM"
 *   4      4     frame_id   (uint32, big-endian, +1 per captured frame)
 *   8      2     chunk_idx  (uint16, big-endian, 0 .. n_chunks-1)
 *   10     2     n_chunks   (uint16, big-endian)
 *   12     4     total_len  (uint32, big-endian, JPEG size in bytes)
 *   16     ...   payload    (<= WCAM_CHUNK bytes of JPEG data)
 *
 * The gateway re-assembles the frame, counts missing chunks / frames and
 * shows the newest complete picture on the WiNDS dashboard.
 *
 * Settings (optional, in the config store):
 *   cam.server       gateway IP              (default 192.168.12.1)
 *   cam.port         UDP port                (default 5006)
 *   cam.interval_ms  min time between frames (default 2000)
 *   cam.flip         0 none,1 flip,2 mirror,3 both (default 3 = rotate 180)
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "mmosal.h"
#include "mmconfig.h"
#include "lwip/sockets.h"
#include "lwip/netif.h"
#include "lwip/ip_addr.h"

#define WCAM_CHUNK      1024u
#define WCAM_HDR        16u
#define WCAM_GAP_MS     3u      /* pause between datagrams (keeps TX queue happy) */

/* provided by peripherals.c */
extern const uint8_t *periphs_get_jpeg_buffer(void);
extern uint32_t periphs_get_live_jpeg_size(void);
extern bool periphs_jpeg_buffer_lock(void);
extern void periphs_jpeg_buffer_unlock(void);

/* incremented in BSP_CAMERA_VsyncEventCallback() every time a new frame is ready */
volatile uint32_t winds_frame_seq = 0;

static uint8_t pkt[WCAM_HDR + WCAM_CHUNK];

static uint32_t cfg_u32(const char *key, uint32_t def)
{
    char buf[16];
    if (mmconfig_read_string(key, buf, sizeof(buf)) > 0)
    {
        return (uint32_t)strtoul(buf, NULL, 10);
    }
    return def;
}

static void put_u32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);  p[3] = (uint8_t)v;
}

static void put_u16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v;
}

static bool network_up(void)
{
    struct netif *n = netif_default;
    return (n != NULL) && netif_is_up(n) && netif_is_link_up(n) &&
           !ip4_addr_isany_val(*netif_ip4_addr(n));
}

static void winds_cam_task(void *arg)
{
    (void)arg;
    char server[24] = "192.168.12.1";
    mmconfig_read_string("cam.server", server, sizeof(server));
    uint32_t port     = cfg_u32("cam.port", 5006);
    uint32_t interval = cfg_u32("cam.interval_ms", 2000);

    struct sockaddr_in dst;
    memset(&dst, 0, sizeof(dst));
    dst.sin_family = AF_INET;
    dst.sin_port = lwip_htons((uint16_t)port);
    dst.sin_addr.s_addr = ipaddr_addr(server);

    printf("WiNDS camera: UDP to %s:%lu every %lu ms, %u B chunks\n",
           server, (unsigned long)port, (unsigned long)interval, WCAM_CHUNK);

    int sock = -1;
    uint32_t last_sent_seq = 0;
    uint32_t frame_id = 0;

    while (1)
    {
        mmosal_task_sleep(interval);

        if (!network_up())
        {
            continue;
        }
        if (sock < 0)
        {
            sock = lwip_socket(AF_INET, SOCK_DGRAM, 0);
            if (sock < 0)
            {
                printf("WiNDS camera: socket() failed\n");
                continue;
            }
        }
        if (winds_frame_seq == last_sent_seq)
        {
            continue;               /* no new picture yet */
        }

        /* Hold the JPEG buffer so the camera does not overwrite it while we send. */
        if (!periphs_jpeg_buffer_lock())
        {
            continue;
        }
        const uint8_t *jpg = periphs_get_jpeg_buffer();
        uint32_t len = periphs_get_live_jpeg_size();
        last_sent_seq = winds_frame_seq;

        if (len < 64 || len > 200000 || jpg[0] != 0xFF || jpg[1] != 0xD8)
        {
            periphs_jpeg_buffer_unlock();
            continue;               /* not a valid JPEG */
        }

        frame_id++;
        uint16_t n_chunks = (uint16_t)((len + WCAM_CHUNK - 1) / WCAM_CHUNK);
        uint32_t t0 = mmosal_get_time_ms();
        unsigned sent = 0;

        for (uint16_t i = 0; i < n_chunks; i++)
        {
            uint32_t off = (uint32_t)i * WCAM_CHUNK;
            uint32_t plen = (len - off) < WCAM_CHUNK ? (len - off) : WCAM_CHUNK;

            memcpy(pkt, "WCAM", 4);
            put_u32(pkt + 4, frame_id);
            put_u16(pkt + 8, i);
            put_u16(pkt + 10, n_chunks);
            put_u32(pkt + 12, len);
            memcpy(pkt + WCAM_HDR, jpg + off, plen);

            /* retry briefly if the stack is out of buffers */
            for (int r = 0; r < 5; r++)
            {
                if (lwip_sendto(sock, pkt, WCAM_HDR + plen, 0,
                                (struct sockaddr *)&dst, sizeof(dst)) >= 0)
                {
                    sent++;
                    break;
                }
                mmosal_task_sleep(10);
            }
            mmosal_task_sleep(WCAM_GAP_MS);
        }
        periphs_jpeg_buffer_unlock();

        printf("WiNDS camera: frame %lu, %lu bytes, %u/%u chunks sent in %lu ms\n",
               (unsigned long)frame_id, (unsigned long)len, sent, n_chunks,
               (unsigned long)(mmosal_get_time_ms() - t0));
    }
}

void winds_cam_udp_start(void)
{
    if (mmosal_task_create(winds_cam_task, NULL, MMOSAL_TASK_PRI_LOW, 1024, "wcam") == NULL)
    {
        printf("WiNDS camera: unable to start task\n");
    }
}

uint32_t winds_cam_flip_setting(void)
{
    return cfg_u32("cam.flip", 3);
}
