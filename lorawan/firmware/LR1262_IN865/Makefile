R=../../../../..
TC=/home/claude/fw/xpack-arm-none-eabi-gcc-13.3.1-1.1/bin/arm-none-eabi-
SRC = $(wildcard Core/Src/*.c) $(wildcard LoRaWAN/App/*.c) LoRaWAN/Target/radio_board_if.c \
 $(addprefix $(R)/Drivers/STM32WLxx_HAL_Driver/Src/stm32wlxx_, hal.c hal_adc.c hal_adc_ex.c hal_cortex.c hal_dma.c hal_dma_ex.c hal_exti.c hal_flash.c hal_flash_ex.c hal_gpio.c hal_pwr.c hal_pwr_ex.c hal_rcc.c hal_rcc_ex.c hal_rtc.c hal_rtc_ex.c hal_subghz.c hal_tim.c hal_tim_ex.c hal_uart.c hal_uart_ex.c ll_adc.c) \
 $(addprefix $(R)/Middlewares/Third_Party/LoRaWAN/, Crypto/cmac.c Crypto/lorawan_aes.c Crypto/soft-se.c LmHandler/LmHandler.c LmHandler/NvmDataMgmt.c LmHandler/Packages/LmhpCompliance.c Mac/LoRaMac.c Mac/LoRaMacAdr.c Mac/LoRaMacClassB.c Mac/LoRaMacCommands.c Mac/LoRaMacConfirmQueue.c Mac/LoRaMacCrypto.c Mac/LoRaMacParser.c Mac/LoRaMacSerializer.c Utilities/utilities.c) \
 $(wildcard $(R)/Middlewares/Third_Party/LoRaWAN/Mac/Region/*.c) \
 $(addprefix $(R)/Middlewares/Third_Party/SubGHz_Phy/stm32_radio_driver/, radio.c radio_driver.c radio_fw.c) \
 $(addprefix $(R)/Utilities/, lpm/tiny_lpm/stm32_lpm.c misc/stm32_mem.c misc/stm32_systime.c misc/stm32_tiny_sscanf.c misc/stm32_tiny_vsnprintf.c sequencer/stm32_seq.c timer/stm32_timer.c trace/adv_trace/stm32_adv_trace.c)
INC = Core/Inc LoRaWAN/App LoRaWAN/Target $(R)/Drivers/STM32WLxx_HAL_Driver/Inc $(R)/Drivers/STM32WLxx_HAL_Driver/Inc/Legacy $(R)/Utilities/trace/adv_trace $(R)/Utilities/misc $(R)/Utilities/sequencer $(R)/Utilities/timer $(R)/Utilities/lpm/tiny_lpm $(R)/Middlewares/Third_Party/LoRaWAN/LmHandler/Packages $(R)/Middlewares/Third_Party/SubGHz_Phy $(R)/Middlewares/Third_Party/SubGHz_Phy/stm32_radio_driver $(R)/Drivers/CMSIS/Device/ST/STM32WLxx/Include $(R)/Middlewares/Third_Party/LoRaWAN/Crypto $(R)/Middlewares/Third_Party/LoRaWAN/Mac/Region $(R)/Middlewares/Third_Party/LoRaWAN/Mac $(R)/Middlewares/Third_Party/LoRaWAN/LmHandler $(R)/Middlewares/Third_Party/LoRaWAN/Utilities $(R)/Drivers/CMSIS/Include
CPU = -mcpu=cortex-m4 -mthumb -mfloat-abi=soft
CFLAGS = $(CPU) -Os -g -std=gnu11 -ffunction-sections -fdata-sections -Wall -Wno-unused-variable -DUSE_HAL_DRIVER -DSTM32WLE5xx -DCORE_CM4 -DDISABLE_PROBE_GPIO $(addprefix -I,$(INC))
LD = STM32CubeIDE/STM32WL55JCIX_FLASH.ld
OBJ = $(patsubst %.c,build/%.o,$(subst $(R)/,ext/,$(SRC))) build/startup.o
all: build/lr1262_in865.bin
build/ext/%.o: $(R)/%.c ; @mkdir -p $(dir $@); $(TC)gcc $(CFLAGS) -c $< -o $@
build/%.o: %.c ; @mkdir -p $(dir $@); $(TC)gcc $(CFLAGS) -c $< -o $@
build/startup.o: $(R)/Drivers/CMSIS/Device/ST/STM32WLxx/Source/Templates/gcc/startup_stm32wle5xx.s ; @mkdir -p build; $(TC)gcc $(CPU) -c $< -o $@
build/lr1262_in865.elf: $(OBJ) ; $(TC)gcc $(CPU) -T$(LD) -Wl,--gc-sections -specs=nano.specs -specs=nosys.specs -Wl,-Map=build/lr1262_in865.map $^ -o $@ -lc -lm ; $(TC)size $@
build/lr1262_in865.bin: build/lr1262_in865.elf ; $(TC)objcopy -O binary $< $@
