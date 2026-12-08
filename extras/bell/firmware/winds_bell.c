/*
 * winds_bell.c  -  WiNDS Lab: remote bell (actuator) controlled from the gateway over UDP
 *
 * Relay module (SRD-05VDC, pins S/+/-) on the mikroBUS socket:
 *     S -> PWM (PE10)    + -> 5V    - -> GND
 *
 * Application-layer protocol, UDP port 5007 on the node:
 *   gateway -> node :  BELL;id=<n>;cmd=on|off|status
 *   node -> gateway :  ACK;id=<n>;bell=<0|1>;on_ms=<ms ringing so far>
 * The gateway resends a command if no ACK arrives, and measures the round-trip time.
 *
 * Safety: the bell switches itself off after bell.max_ms (default 30000 ms) even if the
 * "off" command is lost.
 *
 * Settings (optional, config store): bell.port, bell.max_ms, bell.active_low
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "main.h"
#include "stm32u5xx_ll_gpio.h"
#include "stm32u5xx_ll_bus.h"
#include "mmosal.h"
#include "mmconfig.h"
#include "lwip/sockets.h"

#define BELL_PORT_GPIO  GPIOE
#define BELL_PIN        LL_GPIO_PIN_10      /* mikroBUS PWM */

static bool bell_on = false;
static bool active_low = false;
static uint32_t on_since = 0;

static uint32_t cfg_u32(const char *key, uint32_t def)
{
    char buf[16];
    if (mmconfig_read_string(key, buf, sizeof(buf)) > 0) return (uint32_t)strtoul(buf, NULL, 10);
    return def;
}

static void relay_set(bool on)
{
    bool level = active_low ? !on : on;
    if (level) LL_GPIO_SetOutputPin(BELL_PORT_GPIO, BELL_PIN);
    else       LL_GPIO_ResetOutputPin(BELL_PORT_GPIO, BELL_PIN);
    if (on && !bell_on) on_since = mmosal_get_time_ms();
    bell_on = on;
}

static void relay_init(void)
{
    LL_AHB2_GRP1_EnableClock(LL_AHB2_GRP1_PERIPH_GPIOE);
    relay_set(false);                       /* set the level first, then make it an output */
    LL_GPIO_SetPinOutputType(BELL_PORT_GPIO, BELL_PIN, LL_GPIO_OUTPUT_PUSHPULL);
    LL_GPIO_SetPinPull(BELL_PORT_GPIO, BELL_PIN, LL_GPIO_PULL_NO);
    LL_GPIO_SetPinSpeed(BELL_PORT_GPIO, BELL_PIN, LL_GPIO_SPEED_FREQ_LOW);
    LL_GPIO_SetPinMode(BELL_PORT_GPIO, BELL_PIN, LL_GPIO_MODE_OUTPUT);
}

/* value of "key=" in a "a=1;b=2" style message, copied into out */
static bool get_field(const char *msg, const char *key, char *out, size_t len)
{
    size_t kl = strlen(key);
    const char *p = msg;
    while ((p = strstr(p, key)) != NULL)
    {
        if ((p == msg || p[-1] == ';') && p[kl] == '=')
        {
            p += kl + 1;
            size_t i = 0;
            while (*p && *p != ';' && i + 1 < len) out[i++] = *p++;
            out[i] = 0;
            return true;
        }
        p += kl;
    }
    return false;
}

static void winds_bell_task(void *arg)
{
    (void)arg;
    uint32_t port   = cfg_u32("bell.port", 5007);
    uint32_t max_ms = cfg_u32("bell.max_ms", 30000);
    active_low      = cfg_u32("bell.active_low", 0) != 0;
    relay_init();

    int sock = -1;
    while (sock < 0)
    {
        sock = lwip_socket(AF_INET, SOCK_DGRAM, 0);
        if (sock < 0) { mmosal_task_sleep(1000); continue; }
        struct sockaddr_in me;
        memset(&me, 0, sizeof(me));
        me.sin_family = AF_INET;
        me.sin_port = lwip_htons((uint16_t)port);
        me.sin_addr.s_addr = lwip_htonl(INADDR_ANY);
        if (lwip_bind(sock, (struct sockaddr *)&me, sizeof(me)) < 0)
        {
            lwip_close(sock);
            sock = -1;
            mmosal_task_sleep(1000);
        }
    }
    struct timeval tv = { 0, 200000 };      /* wake every 200 ms to check the safety timer */
    lwip_setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    printf("WiNDS bell: relay on PE10 (mikroBUS PWM), listening on UDP %lu, auto-off %lu ms\n",
           (unsigned long)port, (unsigned long)max_ms);

    char msg[96], id[16], cmd[12], reply[96];
    while (1)
    {
        struct sockaddr_in from;
        socklen_t flen = sizeof(from);
        int n = lwip_recvfrom(sock, msg, sizeof(msg) - 1, 0, (struct sockaddr *)&from, &flen);

        if (bell_on && (mmosal_get_time_ms() - on_since) > max_ms)
        {
            relay_set(false);
            printf("WiNDS bell: auto-off after %lu ms\n", (unsigned long)max_ms);
        }
        if (n <= 0) continue;
        msg[n] = 0;
        if (strncmp(msg, "BELL;", 5) != 0) continue;

        if (!get_field(msg, "id", id, sizeof(id))) strcpy(id, "0");
        if (!get_field(msg, "cmd", cmd, sizeof(cmd))) strcpy(cmd, "status");

        if (strcmp(cmd, "on") == 0)       relay_set(true);
        else if (strcmp(cmd, "off") == 0) relay_set(false);

        uint32_t on_ms = bell_on ? mmosal_get_time_ms() - on_since : 0;
        int rl = snprintf(reply, sizeof(reply), "ACK;id=%s;bell=%d;on_ms=%lu", id, bell_on ? 1 : 0,
                          (unsigned long)on_ms);
        lwip_sendto(sock, reply, (size_t)rl, 0, (struct sockaddr *)&from, flen);
        printf("WiNDS bell: cmd=%s id=%s -> bell %s\n", cmd, id, bell_on ? "ON" : "OFF");
    }
}

void winds_bell_start(void)
{
    if (mmosal_task_create(winds_bell_task, NULL, MMOSAL_TASK_PRI_NORM, 768, "wbell") == NULL)
    {
        printf("WiNDS bell: unable to start task\n");
    }
}
