/*
 * winds_temp_udp.c  -  WiNDS Lab: temperature readings to the gateway over UDP (port 5005)
 *
 * Same datagram format as the earlier winds_sensor firmware:
 *     id=ekh05-01;seq=42;temp=24.6;hum=54.2;t_sht40=26.5
 *   temp    = KY-013 thermistor on mikroBUS AN (PB2, ADC1 channel 17), powered from RST (PB13)
 *             (left out when the sensor is not connected)
 *   hum     = on-board SHT40 relative humidity
 *   t_sht40 = on-board SHT40 temperature
 *   seq     = +1 per datagram, so the gateway can count lost packets
 *
 * Settings (optional, config store): sensor.id, sensor.server, sensor.port,
 * sensor.interval_ms, sensor.temp_offset, sensor.ntc_to_gnd
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "main.h"
#include "stm32u5xx_ll_adc.h"
#include "stm32u5xx_ll_gpio.h"
#include "stm32u5xx_ll_bus.h"
#include "stm32u5xx_ll_pwr.h"
#include "stm32u5xx_ll_rcc.h"
#include "mmosal.h"
#include "mmconfig.h"
#include "lwip/sockets.h"
#include "lwip/netif.h"
#include "demo_temperature.h"

#define NTC_R_FIXED     10000.0f
#define NTC_R0          10000.0f
#define NTC_T0_KELVIN   298.15f
#define NTC_BETA        3950.0f
#define ADC_FULL_SCALE  16383.0f   /* 14-bit */
#define ADC_SAMPLES     16

/* ---------------------------------------------------------------- helpers */

static void fmt_1dp(char *buf, size_t len, float v)
{
    int neg = v < 0;
    unsigned tenths = (unsigned)((neg ? -v : v) * 10.0f + 0.5f);
    if (tenths > 99999u) tenths = 99999u;
    snprintf(buf, len, "%s%u.%u", neg ? "-" : "", (tenths / 10u) % 10000u, tenths % 10u);
}

static void delay_us(uint32_t us)
{
    uint32_t start = DWT->CYCCNT;
    uint32_t cycles = us * (SystemCoreClock / 1000000U);
    while ((DWT->CYCCNT - start) < cycles) { }
}

static void cycle_counter_init(void)
{
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
}

static uint32_t cfg_u32(const char *key, uint32_t def)
{
    char buf[16];
    if (mmconfig_read_string(key, buf, sizeof(buf)) > 0) return (uint32_t)strtoul(buf, NULL, 10);
    return def;
}

static float cfg_float(const char *key, float def)
{
    char buf[16];
    if (mmconfig_read_string(key, buf, sizeof(buf)) > 0) return strtof(buf, NULL);
    return def;
}

static bool network_up(void)
{
    struct netif *n = netif_default;
    return (n != NULL) && netif_is_up(n) && netif_is_link_up(n) &&
           !ip4_addr_isany_val(*netif_ip4_addr(n));
}

/* ---------------------------------------------------------------- KY-013 */

/* mikroBUS 3.3V is not powered on this board: the KY-013 is fed from RST (PB13). */
static void sensor_power_on(void)
{
    LL_AHB2_GRP1_EnableClock(LL_AHB2_GRP1_PERIPH_GPIOB);
    LL_GPIO_SetOutputPin(GPIOB, LL_GPIO_PIN_13);
    LL_GPIO_SetPinOutputType(GPIOB, LL_GPIO_PIN_13, LL_GPIO_OUTPUT_PUSHPULL);
    LL_GPIO_SetPinPull(GPIOB, LL_GPIO_PIN_13, LL_GPIO_PULL_NO);
    LL_GPIO_SetPinSpeed(GPIOB, LL_GPIO_PIN_13, LL_GPIO_SPEED_FREQ_LOW);
    LL_GPIO_SetPinMode(GPIOB, LL_GPIO_PIN_13, LL_GPIO_MODE_OUTPUT);
}

/* Powers up ADC1 for channel 17 (PB2). Done before every reading and undone after,
 * because the demo puts the chip into STOP mode between tasks. */
static bool adc_on(void)
{
    uint32_t t;

    LL_AHB2_GRP1_EnableClock(LL_AHB2_GRP1_PERIPH_GPIOB);
    LL_GPIO_SetPinMode(GPIOB, LL_GPIO_PIN_2, LL_GPIO_MODE_ANALOG);
    LL_GPIO_SetPinPull(GPIOB, LL_GPIO_PIN_2, LL_GPIO_PULL_NO);

    LL_AHB3_GRP1_EnableClock(LL_AHB3_GRP1_PERIPH_PWR);
    LL_PWR_EnableVddA();
    LL_RCC_SetADCDACClockSource(LL_RCC_ADCDAC_CLKSOURCE_SYSCLK);
    LL_AHB2_GRP1_EnableClock(LL_AHB2_GRP1_PERIPH_ADC12);

    if (LL_ADC_IsEnabled(ADC1))
    {
        LL_ADC_Disable(ADC1);
        for (t = 0; t < 10000 && LL_ADC_IsEnabled(ADC1); t++) delay_us(1);
    }

    LL_ADC_SetCommonClock(ADC12_COMMON, LL_ADC_CLOCK_ASYNC_DIV8);
    LL_ADC_DisableDeepPowerDown(ADC1);
    LL_ADC_EnableInternalRegulator(ADC1);
    for (t = 0; t < 1000 && !(ADC1->ISR & ADC_ISR_LDORDY); t++) delay_us(10);

    LL_ADC_StartCalibration(ADC1, LL_ADC_CALIB_OFFSET);
    for (t = 0; t < 100000 && LL_ADC_IsCalibrationOnGoing(ADC1); t++) delay_us(1);
    delay_us(100);

    LL_ADC_SetResolution(ADC1, LL_ADC_RESOLUTION_14B);
    LL_ADC_REG_SetTriggerSource(ADC1, LL_ADC_REG_TRIG_SOFTWARE);
    LL_ADC_REG_SetSequencerLength(ADC1, LL_ADC_REG_SEQ_SCAN_DISABLE);
    LL_ADC_SetChannelPreselection(ADC1, LL_ADC_CHANNEL_17);
    LL_ADC_REG_SetSequencerRanks(ADC1, LL_ADC_REG_RANK_1, LL_ADC_CHANNEL_17);
    LL_ADC_SetChannelSamplingTime(ADC1, LL_ADC_CHANNEL_17, LL_ADC_SAMPLINGTIME_391CYCLES_5);

    LL_ADC_ClearFlag_ADRDY(ADC1);
    LL_ADC_Enable(ADC1);
    for (t = 0; t < 100000 && !LL_ADC_IsActiveFlag_ADRDY(ADC1); t++) delay_us(1);
    return LL_ADC_IsActiveFlag_ADRDY(ADC1) != 0;
}

static void adc_off(void)
{
    uint32_t t;
    if (LL_ADC_IsEnabled(ADC1))
    {
        LL_ADC_Disable(ADC1);
        for (t = 0; t < 10000 && LL_ADC_IsEnabled(ADC1); t++) delay_us(1);
    }
    LL_ADC_DisableInternalRegulator(ADC1);
    LL_ADC_EnableDeepPowerDown(ADC1);
}

static float adc_single(void)
{
    uint32_t t;
    LL_ADC_ClearFlag_EOC(ADC1);
    LL_ADC_REG_StartConversion(ADC1);
    for (t = 0; t < 100000 && !LL_ADC_IsActiveFlag_EOC(ADC1); t++) delay_us(1);
    if (!LL_ADC_IsActiveFlag_EOC(ADC1)) return -1.0f;
    return (float)LL_ADC_REG_ReadConversionData32(ADC1) / ADC_FULL_SCALE;
}

/* A floating AN pin keeps whatever charge it is given; a connected KY-013 does not. */
static bool ky013_connected(void)
{
    float lo, hi;
    LL_GPIO_ResetOutputPin(GPIOB, LL_GPIO_PIN_2);
    LL_GPIO_SetPinOutputType(GPIOB, LL_GPIO_PIN_2, LL_GPIO_OUTPUT_PUSHPULL);
    LL_GPIO_SetPinMode(GPIOB, LL_GPIO_PIN_2, LL_GPIO_MODE_OUTPUT);
    delay_us(20);
    LL_GPIO_SetPinMode(GPIOB, LL_GPIO_PIN_2, LL_GPIO_MODE_ANALOG);
    lo = adc_single();

    LL_GPIO_SetOutputPin(GPIOB, LL_GPIO_PIN_2);
    LL_GPIO_SetPinMode(GPIOB, LL_GPIO_PIN_2, LL_GPIO_MODE_OUTPUT);
    delay_us(20);
    LL_GPIO_SetPinMode(GPIOB, LL_GPIO_PIN_2, LL_GPIO_MODE_ANALOG);
    hi = adc_single();

    return lo >= 0 && hi >= 0 && (hi - lo) < 0.10f;
}

/* Returns true and the temperature if the KY-013 is connected and reads sensibly. */
static bool ky013_read(bool ntc_to_gnd, float *temp_c)
{
    bool ok = false;
    if (adc_on())
    {
        if (ky013_connected())
        {
            float sum = 0;
            int good = 0;
            for (int i = 0; i < ADC_SAMPLES; i++)
            {
                float f = adc_single();
                if (f >= 0) { sum += f; good++; }
            }
            if (good == ADC_SAMPLES)
            {
                float frac = sum / ADC_SAMPLES;
                if (frac > 0.02f && frac < 0.98f)
                {
                    float r = ntc_to_gnd ? NTC_R_FIXED * frac / (1.0f - frac)
                                         : NTC_R_FIXED * (1.0f / frac - 1.0f);
                    *temp_c = 1.0f / (logf(r / NTC_R0) / NTC_BETA + 1.0f / NTC_T0_KELVIN) - 273.15f;
                    ok = (*temp_c > -40.0f && *temp_c < 125.0f);
                }
            }
        }
    }
    adc_off();
    return ok;
}

/* ---------------------------------------------------------------- task */

static void winds_temp_task(void *arg)
{
    (void)arg;
    char node_id[33] = "ekh05-01";
    char server[24] = "192.168.12.1";
    mmconfig_read_string("sensor.id", node_id, sizeof(node_id));
    mmconfig_read_string("sensor.server", server, sizeof(server));
    uint32_t port      = cfg_u32("sensor.port", 5005);
    uint32_t interval  = cfg_u32("sensor.interval_ms", 5000);
    float    offset    = cfg_float("sensor.temp_offset", 0.5f);
    bool     ntc_gnd   = cfg_u32("sensor.ntc_to_gnd", 0) != 0;

    cycle_counter_init();
    sensor_power_on();

    struct sockaddr_in dst;
    memset(&dst, 0, sizeof(dst));
    dst.sin_family = AF_INET;
    dst.sin_port = lwip_htons((uint16_t)port);
    dst.sin_addr.s_addr = ipaddr_addr(server);

    printf("WiNDS temperature: id=%s, UDP to %s:%lu every %lu ms\n",
           node_id, server, (unsigned long)port, (unsigned long)interval);

    int sock = -1;
    uint32_t seq = 0;

    while (1)
    {
        mmosal_task_sleep(interval);
        if (!network_up()) continue;
        if (sock < 0)
        {
            sock = lwip_socket(AF_INET, SOCK_DGRAM, 0);
            if (sock < 0) { printf("WiNDS temperature: socket() failed\n"); continue; }
        }

        char msg[128], t1[12], h[12], t2[12];
        float ky;
        bool ky_ok = ky013_read(ntc_gnd, &ky);
        th_value_t th = get_th_values();

        seq++;
        int len = snprintf(msg, sizeof(msg), "id=%s;seq=%lu", node_id, (unsigned long)seq);
        if (ky_ok)
        {
            fmt_1dp(t1, sizeof(t1), ky + offset);
            len += snprintf(msg + len, sizeof(msg) - (size_t)len, ";temp=%s", t1);
        }
        fmt_1dp(h, sizeof(h), th.humidity_milli_RH / 1000.0f);
        fmt_1dp(t2, sizeof(t2), th.temperature_milli_degC / 1000.0f);
        len += snprintf(msg + len, sizeof(msg) - (size_t)len, ";hum=%s;t_sht40=%s", h, t2);

        lwip_sendto(sock, msg, (size_t)len, 0, (struct sockaddr *)&dst, sizeof(dst));
        printf("WiNDS temperature: %s%s\n", msg, ky_ok ? "" : "   (KY-013 NOT CONNECTED)");
    }
}

void winds_temp_udp_start(void)
{
    if (mmosal_task_create(winds_temp_task, NULL, MMOSAL_TASK_PRI_LOW, 1024, "wtemp") == NULL)
    {
        printf("WiNDS temperature: unable to start task\n");
    }
}
