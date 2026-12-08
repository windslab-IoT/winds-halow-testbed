#!/bin/bash
# Run ON THE PC (after apply_cam.sh): adds "temperature over UDP" to the EKH05 demo project.
set -e
HERE="$(cd "$(dirname "$0")" && pwd)"
P=~/STM32Cube/Repository/Packs/MorseMicro/MM_IoT/1.11.0/HaLow_example_spi
D=$P/Middlewares/Third_Party/MorseMicro_MM_IoT/Example/EKH05-Demo
F=$D/peripherals.c
grep -q "winds_cam_udp_start();" "$F" || { echo "Run apply_cam.sh first."; exit 1; }

cp "$HERE/winds_temp_udp.c" "$D/"
if grep -q "winds_temp_udp_start" "$F"; then
	echo "peripherals.c already starts the temperature task."
else
	perl -0pi -e 's/(uint32_t winds_cam_flip_setting\(void\);\n)/$1void winds_temp_udp_start(void);\n/' "$F"
	perl -0pi -e 's/(    winds_cam_udp_start\(\);\n)/$1    winds_temp_udp_start();\n/' "$F"
fi
n=$(grep -c "winds_temp_udp_start" "$F")
[ "$n" -eq 2 ] && echo "OK: winds_temp_udp.c added and peripherals.c patched." || echo "WARNING: found $n of 2 lines - send this output to Claude."
