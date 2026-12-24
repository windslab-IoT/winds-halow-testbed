/**
  * radio_board_if.c - Elecrow LR1262 LoRaWAN node module (STM32WLE5CC)
  * Values taken from the module's original Elecrow firmware (backup analysis):
  *   RF switch : PB8 = RX path, PB12 = TX path (HP), PB0 driven low
  *   TX        : RFO_HP only, max 22 dBm (LP max 15 dBm)
  *   TCXO      : no (32 MHz crystal, default trim 0x20)
  *   DC/DC     : yes
  */
#include "radio_board_if.h"
#include "radio_conf.h"

/* Run-time test options (AT+RBI), kept in TAMP->BKP19R (survives ATZ reset)
 * bit0 TCXO, bit1 DCDC, bit2 swap RF-switch pins, bit3 use LP PA, bit4 PB0 high */
#define RBI_DEFAULT  0x03u   /* TCXO + DCDC: confirmed working on LR1262 (joined TTN IN865) */
uint32_t RBI_GetOptions(void)
{
  __HAL_RCC_RTCAPB_CLK_ENABLE();
  uint32_t v = TAMP->BKP19R;
  if ((v >> 8) != 0xA5u) { v = 0xA500u | RBI_DEFAULT; }
  return v & 0xFFu;
}
void RBI_SetOptions(uint32_t opt)
{
  HAL_PWR_EnableBkUpAccess();
  __HAL_RCC_RTCAPB_CLK_ENABLE();
  TAMP->BKP19R = 0xA500u | (opt & 0xFFu);
}
#define OPT(b) ((RBI_GetOptions() >> (b)) & 1u)

#define RF_SW_PORT   GPIOB
#define RF_SW_RX     (OPT(2) ? GPIO_PIN_12 : GPIO_PIN_8)
#define RF_SW_TX     (OPT(2) ? GPIO_PIN_8 : GPIO_PIN_12)
#define RF_SW_AUX    GPIO_PIN_0

int32_t RBI_Init(void)
{
  GPIO_InitTypeDef gpio = {0};
  __HAL_RCC_GPIOB_CLK_ENABLE();
  gpio.Mode  = GPIO_MODE_OUTPUT_PP;
  gpio.Pull  = GPIO_NOPULL;
  gpio.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
  gpio.Pin   = GPIO_PIN_8 | GPIO_PIN_12;
  HAL_GPIO_Init(RF_SW_PORT, &gpio);
  HAL_GPIO_WritePin(RF_SW_PORT, GPIO_PIN_8 | GPIO_PIN_12, GPIO_PIN_RESET);
  if (!OPT(0))   /* PB0 is VDDTCXO: leave it to the radio in TCXO mode */
  {
    gpio.Pin = RF_SW_AUX;
    HAL_GPIO_Init(RF_SW_PORT, &gpio);
    HAL_GPIO_WritePin(RF_SW_PORT, RF_SW_AUX, OPT(4) ? GPIO_PIN_SET : GPIO_PIN_RESET);
  }
  return 0;
}

int32_t RBI_DeInit(void)
{
  HAL_GPIO_WritePin(RF_SW_PORT, RF_SW_TX | RF_SW_RX, GPIO_PIN_RESET);
  return 0;
}

int32_t RBI_ConfigRFSwitch(RBI_Switch_TypeDef Config)
{
  switch (Config)
  {
    case RBI_SWITCH_OFF:
      HAL_GPIO_WritePin(RF_SW_PORT, RF_SW_RX, GPIO_PIN_RESET);
      HAL_GPIO_WritePin(RF_SW_PORT, RF_SW_TX, GPIO_PIN_RESET);
      break;
    case RBI_SWITCH_RX:
      HAL_GPIO_WritePin(RF_SW_PORT, RF_SW_RX, GPIO_PIN_SET);
      HAL_GPIO_WritePin(RF_SW_PORT, RF_SW_TX, GPIO_PIN_RESET);
      break;
    case RBI_SWITCH_RFO_LP:
    case RBI_SWITCH_RFO_HP:
      HAL_GPIO_WritePin(RF_SW_PORT, RF_SW_RX, GPIO_PIN_RESET);
      HAL_GPIO_WritePin(RF_SW_PORT, RF_SW_TX, GPIO_PIN_SET);
      break;
    default:
      break;
  }
  return 0;
}

int32_t RBI_GetTxConfig(void)            { return OPT(3) ? RBI_CONF_RFO_LP : RBI_CONF_RFO_HP; }
int32_t RBI_IsTCXO(void)                 { return (int32_t)OPT(0); }
int32_t RBI_IsDCDC(void)                 { return (int32_t)OPT(1); }

int32_t RBI_GetRFOMaxPowerConfig(RBI_RFOMaxPowerConfig_TypeDef Config)
{
  return (Config == RBI_RFO_LP_MAXPOWER) ? 15 : 22;
}
