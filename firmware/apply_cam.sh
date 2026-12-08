#!/bin/bash
# Run ON THE PC: adds "camera over UDP" to the EKH05 demo project.
set -e
HERE="$(cd "$(dirname "$0")" && pwd)"
P=~/STM32Cube/Repository/Packs/MorseMicro/MM_IoT/1.11.0/HaLow_example_spi
D=$P/Middlewares/Third_Party/MorseMicro_MM_IoT/Example/EKH05-Demo
F=$D/peripherals.c
[ -f "$F" ] || { echo "Cannot find $F"; exit 1; }

cp "$HERE/winds_cam_udp.c" "$D/"
[ -f "$F.orig" ] || cp "$F" "$F.orig"

if grep -q "winds_frame_seq" "$F"; then
	echo "peripherals.c is already patched."
else
	perl -0pi -e 's/(#include "w25q16jv.h"\n)/$1\n\/* WiNDS Lab: camera over UDP (winds_cam_udp.c) *\/\nextern volatile uint32_t winds_frame_seq;\nvoid winds_cam_udp_start(void);\nuint32_t winds_cam_flip_setting(void);\n/' "$F"
	perl -0pi -e 's/(        image_data_ptr = JPEG_buffer;\n)/$1        winds_frame_seq++;\n/' "$F"
	perl -0pi -e 's/(    BSP_CAMERA_SetLightMode\(0, CAMERA_LIGHT_HOME\);\n)/$1    BSP_CAMERA_SetMirrorFlip(0, winds_cam_flip_setting());\n/' "$F"
	perl -0pi -e 's/(    periphs_task_p = mmosal_task_create\(periphs_task)/    winds_cam_udp_start();\n$1/' "$F"
fi

n=$(grep -c "winds_frame_seq\|winds_cam_udp_start\|winds_cam_flip_setting" "$F")
if [ "$n" -ge 6 ]; then
	echo "OK: winds_cam_udp.c added and peripherals.c patched ($n lines)."
else
	echo "WARNING: only $n of 6 patch lines found - send this output to Claude."
fi
