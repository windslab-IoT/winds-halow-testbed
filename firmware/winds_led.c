/*
 * winds_led.c  -  WiNDS Lab: LED on the EKH05 switched from the gateway over UDP
 *
 * Wiring (external LED on the mikroBUS socket):
 *     PWM pin (PE10) -> 330 ohm resistor -> LED long leg (+)
 *     LED short leg (-) -> GND
 *
 * Application-layer protocol, UDP port 5009 on the node:
 *   gateway -> node :  LED;id=<n>;cmd=on|off|blink|status
 *   node -> gateway :  ACK;id=<n>;led=<0|1>;mode=<0 off|1 on|2 blink>
 * The gateway resends a command if no ACK arrives, and measures the round-trip time.
 *
 * Settings (optional, config store): led.port (5009), led.blink_ms (500)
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

#define LED_GPIO  GPIOE
#define LED_PIN   LL_GPIO_PIN_10      /* mikroBUS PWM */

enum { MODE_OFF = 0, MODE_ON = 1, MODE_BLINK = 2 };
static int mode = MODE_OFF;
static bool lit = false;

static uint32_t cfg_u32(const char *key, uint32_t def)
{
    char buf[16];
    if (mmconfig_read_string(key, buf, sizeof(buf)) > 0) return (uint32_t)strtoul(buf, NULL, 10);
    return def;
}

static void led_set(bool on)
{
    if (on) LL_GPIO_SetOutputPin(LED_GPIO, LED_PIN);
    else    LL_GPIO_ResetOutputPin(LED_GPIO, LED_PIN);
    lit = on;
}

static void led_init(void)
{
    LL_AHB2_GRP1_EnableClock(LL_AHB2_GRP1_PERIPH_GPIOE);
    led_set(false);
    LL_GPIO_SetPinOutputType(LED_GPIO, LED_PIN, LL_GPIO_OUTPUT_PUSHPULL);
    LL_GPIO_SetPinPull(LED_GPIO, LED_PIN, LL_GPIO_PULL_NO);
    LL_GPIO_SetPinSpeed(LED_GPIO, LED_PIN, LL_GPIO_SPEED_FREQ_LOW);
    LL_GPIO_SetPinMode(LED_GPIO, LED_PIN, LL_GPIO_MODE_OUTPUT);
}

/* value of "key=" in a "a=1;b=2" style message */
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

static void winds_led_task(void *arg)
{
    (void)arg;
    uint32_t port     = cfg_u32("led.port", 5009);
    uint32_t blink_ms = cfg_u32("led.blink_ms", 500);
    if (blink_ms < 50) blink_ms = 50;
    led_init();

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
    struct timeval tv = { 0, 50000 };       /* wake every 50 ms to drive the blinking */
    lwip_setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    printf("WiNDS LED: on PE10 (mikroBUS PWM), listening on UDP %lu\n", (unsigned long)port);

    uint32_t next_toggle = 0;
    char msg[96], id[16], cmd[12], reply[96];
    while (1)
    {
        struct sockaddr_in from;
        socklen_t flen = sizeof(from);
        int n = lwip_recvfrom(sock, msg, sizeof(msg) - 1, 0, (struct sockaddr *)&from, &flen);

        if (mode == MODE_BLINK && (int32_t)(mmosal_get_time_ms() - next_toggle) >= 0)
        {
            led_set(!lit);
            next_toggle = mmosal_get_time_ms() + blink_ms;
        }
        if (n <= 0) continue;
        msg[n] = 0;
        if (strncmp(msg, "LED;", 4) != 0) continue;

        if (!get_field(msg, "id", id, sizeof(id))) strcpy(id, "0");
        if (!get_field(msg, "cmd", cmd, sizeof(cmd))) strcpy(cmd, "status");

        if (strcmp(cmd, "on") == 0)         { mode = MODE_ON;  led_set(true); }
        else if (strcmp(cmd, "off") == 0)   { mode = MODE_OFF; led_set(false); }
        else if (strcmp(cmd, "blink") == 0) { mode = MODE_BLINK; led_set(true); next_toggle = mmosal_get_time_ms() + blink_ms; }

        int rl = snprintf(reply, sizeof(reply), "ACK;id=%s;led=%d;mode=%d", id, lit ? 1 : 0, mode);
        lwip_sendto(sock, reply, (size_t)rl, 0, (struct sockaddr *)&from, flen);
        printf("WiNDS LED: cmd=%s id=%s -> %s\n", cmd, id,
               mode == MODE_ON ? "ON" : mode == MODE_BLINK ? "BLINKING" : "OFF");
    }
}

void winds_led_start(void)
{
    if (mmosal_task_create(winds_led_task, NULL, MMOSAL_TASK_PRI_NORM, 768, "wled") == NULL)
    {
        printf("WiNDS LED: unable to start task\n");
    }
}
