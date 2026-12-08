# Shared helpers for the WiNDS Lab HaLow gateway scripts (sourced, not run).
DATA=${HALOW_DATA:-/tmp/halow}
mkdir -p "$DATA"

# --- query-string parameter: get_param name ---
get_param() { echo "&$QUERY_STRING" | sed -n "s/.*&$1=\([^&]*\).*/\1/p" | head -n1; }

# --- HaLow radio / interface from /etc/config/wireless ---
halow_detect() {
	RADIO=""
	for r in $(uci -q show wireless | sed -n "s/^wireless\.\([^.=]*\)=wifi-device$/\1/p"); do
		case "$(uci -q get wireless.$r.type)" in *morse*) RADIO=$r ;; esac
	done
	RADIO=${RADIO:-radio2}
	SEC=$(uci -q show wireless | sed -n "s/^wireless\.\([^.]*\)\.device='$RADIO'$/\1/p" | head -n1)
	SSID=$(uci -q get wireless.$SEC.ssid)
	CHAN=$(uci -q get wireless.$RADIO.channel)
	ENC=$(uci -q get wireless.$SEC.encryption)
	IFNAME=$(uci -q get wireless.$SEC.ifname)
	IFNAME=${IFNAME:-wlan0}
}

# --- login check: the page sends its rpcd/LuCI session id as ?s=<32 hex> ---
deny() {
	echo "Status: 401 Unauthorized"
	echo "Content-Type: application/json"
	echo ""
	echo '{"error":"auth"}'
	exit 0
}
require_auth() {
	TOKEN=$(get_param s)
	case "$TOKEN" in "" | *[!0-9a-f]*) deny ;; esac
	[ ${#TOKEN} -eq 32 ] || deny
	ubus call session list "{\"ubus_rpc_session\":\"$TOKEN\"}" >/dev/null 2>&1 || deny
}

json_headers() {
	echo "Content-Type: application/json"
	echo "Cache-Control: no-store"
	echo ""
}

# --- `iw station dump/get` output (stdin) -> JSON objects, comma separated ---
station_json() {
	awk '
	function num(v) { return (v == "" ? "null" : v) }
	function rest(s) { sub(/^[^:]*:[ \t]*/, "", s); return s }
	function out() {
		printf "%s{\"mac\":\"%s\",\"inactive\":%s,\"signal\":%s,\"signal_avg\":%s,\"txp\":%s,\"rxp\":%s,\"txf\":%s,\"txr\":%s,\"txb\":%s,\"rxb\":%s,\"tx\":\"%s\",\"rx\":\"%s\",\"connected\":%s}",
			(n++ ? "," : ""), mac, num(ina), num(sig), num(sga), num(txp), num(rxp), num(txf), num(txr), num(txb), num(rxb), tx, rx, num(con)
	}
	/^Station/ { if (mac != "") out(); mac=$2; ina=sig=sga=txp=rxp=txf=txr=txb=rxb=con=tx=rx="" }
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
