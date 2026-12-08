/*
 * winds_rtest.c  -  WiNDS Lab: application-layer link test traffic (for the relay test)
 *
 * The node sends numbered UDP test packets to the gateway (port 5008). The gateway
 * answers every packet with a short echo, so this node can measure the round-trip
 * time at the application layer. The gateway counts the uplink packets (loss, jitter,
 * throughput) and shows everything on the WiNDS dashboard.
 *
 * Test packet (node -> gateway), all numbers big-endian:
 *   0  4  "WRTS"
 *   4  1  epoch      test run number (set by the gateway, "Reset" starts a new run)
 *   5  1  flags      bit0 = test running (0 = keep-alive probe, not counted)
 *   6  1  rssi       signal of this node's AP in dBm (int8, -128 = unknown)
 *   7  1  reserved
 *   8  4  seq        1, 2, 3, ... per run (0 = probe)
 *   12 4  t_ms       node clock when sent
 *   16 4  echo_rx    echoes received so far in this run
 *   20 4  rtt_sum    sum of all round-trip times in this run (ms)
 *   24 2  rtt_min    ms
 *   26 2  rtt_max    ms
 *   28 2  rtt_last   ms
 *   30 2  size       total packet size in bytes
 *   32 .. padding up to "size"
 *
 * Echo (gateway -> node), 20 bytes:
 *   "WRTE" | seq u32 | t_ms u32 | interval_ms u16 | size u16 | epoch u8 | run u8 | 2 reserved
 * The echo also carries the test settings chosen on the dashboard, so the rate,
 * packet size and start/stop can be changed in the field without reflashing.
 *
 * Optional config-store keys: rtest.server (192.168.12.1), rtest.port (5008),
 *   rtest.interval_ms (200), rtest.size (200)
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "mmosal.h"
#include "mmconfig.h"
#include "lwip/sockets.h"
#include "lwip/netif.h"
#include "lwip/ip_addr.h"

/* RSSI of the AP we are connected to; weak so the build still links if the SDK lacks it */
extern int32_t mmwlan_get_rssi(void) __attribute__((weak));

#define RT_HDR      32u
#define RT_MAXSIZE  1400u
#define RT_MINIVL   20u

static uint8_t pkt[RT_MAXSIZE];

static uint32_t cfg_u32(const char *key, uint32_t def)
{
    char buf[16];
    if (mmconfig_read_string(key, buf, sizeof(buf)) > 0) return (uint32_t)strtoul(buf, NULL, 10);
    return def;
}
static void put_u32(uint8_t *p, uint32_t v) { p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v; }
static void put_u16(uint8_t *p, uint16_t v) { p[0] = v >> 8; p[1] = v; }
static uint32_t get_u32(const uint8_t *p) { return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3]; }
static uint16_t get_u16(const uint8_t *p) { return (uint16_t)((p[0] << 8) | p[1]); }

static bool network_up(void)
{
    struct netif *n = netif_default;
    return (n != NULL) && netif_is_up(n) && netif_is_link_up(n) &&
           !ip4_addr_isany_val(*netif_ip4_addr(n));
}

static int8_t read_rssi(void)
{
    if (mmwlan_get_rssi == NULL) return -128;
    int32_t r = mmwlan_get_rssi();
    if (r < -127 || r > 0) return -128;
    return (int8_t)r;
}

static void winds_rtest_task(void *arg)
{
    (void)arg;
    char server[24] = "192.168.12.1";
    mmconfig_read_string("rtest.server", server, sizeof(server));
    uint32_t port     = cfg_u32("rtest.port", 5008);
    uint32_t interval = cfg_u32("rtest.interval_ms", 200);
    uint32_t size     = cfg_u32("rtest.size", 200);
    bool run = true;
    uint8_t epoch = 0;

    uint32_t seq = 0, echo_rx = 0, rtt_sum = 0;
    uint16_t rtt_min = 0xFFFF, rtt_max = 0, rtt_last = 0;

    struct sockaddr_in to;
    memset(&to, 0, sizeof(to));
    to.sin_family = AF_INET;
    to.sin_port = lwip_htons((uint16_t)port);
    to.sin_addr.s_addr = ipaddr_addr(server);

    int sock = -1;
    uint32_t next_send = 0, next_print = 0;
    printf("WiNDS relay-test: sending to %s:%lu every %lu ms, %lu bytes\n", server,
           (unsigned long)port, (unsigned long)interval, (unsigned long)size);

    while (1)
    {
        if (!network_up())
        {
            mmosal_task_sleep(500);
            continue;
        }
        if (sock < 0)
        {
            sock = lwip_socket(AF_INET, SOCK_DGRAM, 0);
            if (sock < 0) { mmosal_task_sleep(1000); continue; }
            struct timeval tv = { 0, 10000 };       /* 10 ms receive timeout */
            lwip_setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        }

        uint32_t now = mmosal_get_time_ms();
        if ((int32_t)(now - next_send) >= 0)
        {
            uint32_t len = run ? size : RT_HDR;
            if (len < RT_HDR) len = RT_HDR;
            if (len > RT_MAXSIZE) len = RT_MAXSIZE;
            memset(pkt, 0, len);
            memcpy(pkt, "WRTS", 4);
            pkt[4] = epoch;
            pkt[5] = run ? 1 : 0;
            pkt[6] = (uint8_t)read_rssi();
            put_u32(pkt + 8, run ? ++seq : 0);
            put_u32(pkt + 12, now);
            put_u32(pkt + 16, echo_rx);
            put_u32(pkt + 20, rtt_sum);
            put_u16(pkt + 24, rtt_min == 0xFFFF ? 0 : rtt_min);
            put_u16(pkt + 26, rtt_max);
            put_u16(pkt + 28, rtt_last);
            put_u16(pkt + 30, (uint16_t)len);
            for (uint32_t i = RT_HDR; i < len; i++) pkt[i] = (uint8_t)i;
            lwip_sendto(sock, pkt, len, 0, (struct sockaddr *)&to, sizeof(to));
            next_send = now + (run ? interval : 1000);
        }

        /* read echoes until the next packet is due */
        uint8_t in[24];
        int n = lwip_recv(sock, in, sizeof(in), 0);
        if (n >= 20 && memcmp(in, "WRTE", 4) == 0)
        {
            uint32_t eseq = get_u32(in + 4), t = get_u32(in + 8);
            uint16_t g_ivl = get_u16(in + 12), g_size = get_u16(in + 14);
            uint8_t g_epoch = in[16], g_run = in[17];

            if (g_epoch != epoch)
            {
                /* new test run started from the dashboard: start counting again */
                epoch = g_epoch;
                seq = echo_rx = rtt_sum = 0;
                rtt_min = 0xFFFF; rtt_max = rtt_last = 0;
                printf("WiNDS relay-test: new run %u\n", epoch);
            }
            else if (eseq != 0 && eseq <= seq)
            {
                uint32_t rtt = mmosal_get_time_ms() - t;
                if (rtt > 65535) rtt = 65535;
                echo_rx++;
                rtt_sum += rtt;
                rtt_last = (uint16_t)rtt;
                if (rtt < rtt_min) rtt_min = (uint16_t)rtt;
                if (rtt > rtt_max) rtt_max = (uint16_t)rtt;
            }
            if (g_ivl >= RT_MINIVL && g_ivl <= 10000 && g_ivl != interval)
            {
                interval = g_ivl;
                if ((int32_t)(next_send - (mmosal_get_time_ms() + interval)) > 0)
                    next_send = mmosal_get_time_ms() + interval;
            }
            if (g_size >= RT_HDR && g_size <= RT_MAXSIZE) size = g_size;
            if ((g_run != 0) != run)
            {
                run = (g_run != 0);
                next_send = mmosal_get_time_ms();
                printf("WiNDS relay-test: %s\n", run ? "started" : "stopped");
            }
        }

        now = mmosal_get_time_ms();
        if ((int32_t)(now - next_print) >= 0)
        {
            next_print = now + 10000;
            if (run && seq)
            {
                printf("WiNDS relay-test: run %u, sent %lu, echoes %lu (%lu%%), RTT avg %lu min %u max %u ms, RSSI %d dBm\n",
                       epoch, (unsigned long)seq, (unsigned long)echo_rx,
                       (unsigned long)(100u * echo_rx / seq),
                       (unsigned long)(echo_rx ? rtt_sum / echo_rx : 0),
                       rtt_min == 0xFFFF ? 0 : rtt_min, rtt_max, read_rssi());
            }
        }
    }
}

void winds_rtest_start(void)
{
    if (mmosal_task_create(winds_rtest_task, NULL, MMOSAL_TASK_PRI_LOW, 1024, "wrtest") == NULL)
    {
        printf("WiNDS relay-test: unable to start task\n");
    }
}
