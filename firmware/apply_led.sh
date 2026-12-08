#!/bin/bash
# Run ON THE PC: adds the remote-controlled LED (UDP port 5009) to the EKH05 firmware.
set -e
HERE="$(cd "$(dirname "$0")" && pwd)"
P=~/STM32Cube/Repository/Packs/MorseMicro/MM_IoT/1.11.0/HaLow_example_spi
D=$P/Middlewares/Third_Party/MorseMicro_MM_IoT/Example/EKH05-Demo
F=$D/peripherals.c
[ -f "$F" ] || { echo "Cannot find $F"; exit 1; }
grep -q "winds_cam_udp_start();" "$F" || { echo "Camera code not found in peripherals.c - send this output to Claude."; exit 1; }
if grep -q "winds_bell_start" "$F"; then
	echo "The bell code is also in peripherals.c and uses the same pin (PE10) - send this output to Claude."; exit 1
fi

cp "$HERE/winds_led.c" "$D/"
if grep -q "winds_led_start" "$F"; then
	echo "peripherals.c already starts the LED task."
else
	cp "$F" "$F.before-led"
	perl -0pi -e 's/(uint32_t winds_cam_flip_setting\(void\);\n)/$1void winds_led_start(void);\n/' "$F"
	perl -0pi -e 's/(    winds_cam_udp_start\(\);\n)/$1    winds_led_start();\n/' "$F"
fi
n=$(grep -c "winds_led_start" "$F")
if [ "$n" -eq 2 ]; then
	echo "OK: winds_led.c added and peripherals.c patched."
	echo "Now in STM32CubeIDE: right-click the project -> Refresh, then build (hammer)."
else
	echo "WARNING: found $n of 2 lines - send this output to Claude."
fi
