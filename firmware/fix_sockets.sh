#!/bin/bash
# Run ON THE PC: raises the lwIP UDP socket limits in the EKH05 project, so the camera,
# temperature, relay-test and LED tasks can all open their sockets.
P=~/STM32Cube/Repository/Packs/MorseMicro/MM_IoT/1.11.0/HaLow_example_spi
FILES=$(find "$P" -name lwipopts.h 2>/dev/null)
[ -z "$FILES" ] && { echo "lwipopts.h not found under $P - send this output to Claude."; exit 1; }

for F in $FILES; do
	echo "== $F"
	if grep -q "WiNDS socket limits" "$F"; then
		echo "   already patched"
	else
		cp "$F" "$F.before-sockets"
		{
			echo "/* WiNDS socket limits: camera + temperature + relay test + LED + system */"
			echo "#define MEMP_NUM_UDP_PCB   (10)"
			echo "#define MEMP_NUM_NETCONN   (10)"
			echo ""
			cat "$F.before-sockets"
		} > "$F"
		echo "   patched"
	fi
	grep -n "define MEMP_NUM_UDP_PCB\|define MEMP_NUM_NETCONN" "$F" | sed 's/^/   /'
done
echo
echo "Now in STM32CubeIDE: Project -> Clean..., then build (hammer) and flash."
