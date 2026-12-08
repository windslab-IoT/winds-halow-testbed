#!/bin/sh
# Samples every HaLow station's (and mesh peer's) counters every 30 s for the node graphs.
# Keeps the last 120 samples (1 hour) per MAC in /tmp/halow/<mac>.log
. "${HALOW_LIB:-/usr/lib/halow}/common.sh"
. "${HALOW_LIB:-/usr/lib/halow}/relay.sh"
INTERVAL=${HALOW_INTERVAL:-30}

while true; do
	TS=$(date +%s)
	halow_ifaces | while read -r i t; do
		[ "$t" = ap ] || [ "$t" = mesh ] || continue
		iw dev "$i" station dump 2>/dev/null
	done | awk -v ts="$TS" '
	function num(v) { return (v == "" ? "null" : v) }
	function out() { printf "%s {\"ts\":%d,\"txp\":%s,\"rxp\":%s,\"txf\":%s,\"txr\":%s,\"sig\":%s,\"rate\":%s}\n", mac, ts, num(txp), num(rxp), num(txf), num(txr), num(sig), num(rate) }
	/^Station/ { if (mac != "") out(); mac=$2; txp=rxp=txf=txr=sig=rate="" }
	/^\ttx packets:/ { txp=$3 }
	/^\trx packets:/ { rxp=$3 }
	/^\ttx failed:/  { txf=$3 }
	/^\ttx retries:/ { txr=$3 }
	/^\tsignal:/     { sig=$2 }
	/^\ttx bitrate:/ { rate=($3 ~ /^[0-9.]+$/ ? $3 : "") }
	END { if (mac != "") out() }' | while read -r mac json; do
		f="$DATA/$(echo "$mac" | tr -d :).log"
		echo "$json" >> "$f"
		tail -n 120 "$f" > "$f.tmp" && mv "$f.tmp" "$f"
	done
	sleep "$INTERVAL"
done
