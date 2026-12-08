# WiNDS Lab: helpers for gateways with a HaLow mesh / relay (sourced after common.sh).

# HaLow interfaces on this gateway, one "<ifname> <ap|mesh|other>" per line
halow_ifaces() {
	L=$(iwinfo 2>/dev/null | awk '/^[^ \t]/ { i = $1 } /dot11ah/ { print i }')
	if [ -z "$L" ]; then halow_detect; L=$IFNAME; fi
	for i in $L; do
		t=$(iw dev "$i" info 2>/dev/null | sed -n 's/^[ \t]*type //p')
		case "$t" in
			AP) echo "$i ap" ;;
			"mesh point") echo "$i mesh" ;;
			*) echo "$i other" ;;
		esac
	done
}

# stations directly connected to the gateway's HaLow AP(s) -> JSON objects
halow_stations() {
	halow_ifaces | while read -r i t; do
		[ "$t" = ap ] && iw dev "$i" station dump 2>/dev/null
	done | station_json
}

# station details for one MAC on any HaLow AP of this gateway
halow_station_get() {
	halow_ifaces | while read -r i t; do
		[ "$t" = ap ] || continue
		iw dev "$i" station get "$1" 2>/dev/null && break
	done | station_json
}

# mesh peers (relays) -> JSON objects
halow_mesh_peers() {
	halow_ifaces | while read -r i t; do
		[ "$t" = mesh ] && iw dev "$i" station dump 2>/dev/null
	done | awk '
	function num(v) { return (v == "" ? "null" : v) }
	function rest(s) { sub(/^[^:]*:[ \t]*/, "", s); return s }
	function out() {
		printf "%s{\"mac\":\"%s\",\"plink\":\"%s\",\"inactive\":%s,\"signal\":%s,\"signal_avg\":%s,\"txp\":%s,\"rxp\":%s,\"txf\":%s,\"txr\":%s,\"txb\":%s,\"rxb\":%s,\"tx\":\"%s\",\"rx\":\"%s\",\"connected\":%s}",
			(n++ ? "," : ""), mac, pl, num(ina), num(sig), num(sga), num(txp), num(rxp), num(txf), num(txr), num(txb), num(rxb), tx, rx, num(con)
	}
	/^Station/ { if (mac != "") out(); mac=$2; pl=ina=sig=sga=txp=rxp=txf=txr=txb=rxb=con=tx=rx="" }
	/^\tmesh plink:/    { pl=$3 }
	/^\tinactive time:/ { ina=$3 }
	/^\tsignal:/        { sig=$2 }
	/^\tsignal avg:/    { sga=$3 }
	/^\ttx packets:/    { txp=$3 }
	/^\trx packets:/    { rxp=$3 }
	/^\ttx failed:/     { txf=$3 }
	/^\ttx retries:/    { txr=$3 }
	/^\ttx bytes:/      { txb=$3 }
	/^\trx bytes:/      { rxb=$3 }
	/^\ttx bitrate:/    { tx=rest($0) }
	/^\trx bitrate:/    { rx=rest($0) }
	/^\tconnected time:/ { con=$3 }
	END { if (mac != "") out() }'
}

# SSID / security of the HaLow AP (not the mesh interface)
halow_ap_info() {
	for sec in $(uci -q show wireless | sed -n "s/^wireless\.\([^.]*\)\.mode='ap'$/\1/p"); do
		[ "$(uci -q get wireless.$sec.device)" = "$RADIO" ] && { SSID=$(uci -q get wireless.$sec.ssid); ENC=$(uci -q get wireless.$sec.encryption); }
	done
}

json_file() { c=$(cat "$1" 2>/dev/null); [ -z "$c" ] && c=$2; echo "$c"; }
