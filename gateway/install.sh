#!/bin/sh
# WiNDS Lab HaLow dashboard - full install on the EKH19 gateway.
# Copy this whole "gateway" folder to the gateway, then run:
#     scp -O -r gateway root@192.168.8.1:/tmp/winds
#     ssh root@192.168.8.1 "sh /tmp/winds/install.sh"
set -e
D=$(cd "$(dirname "$0")" && pwd)

# backup of what is there now
B=/root/winds-backup-$(date +%Y%m%d-%H%M%S)
mkdir -p "$B"
for f in /www/halow/index.html /www/cgi-bin/node /www/cgi-bin/status; do [ -f "$f" ] && cp "$f" "$B/"; done
echo "Old files saved in $B"

# 1. receivers, helpers and services
mkdir -p /usr/lib/halow /etc/halow
cp "$D"/lib/* /usr/lib/halow/
cp "$D"/init/* /etc/init.d/
chmod +x /usr/lib/halow/*.sh /etc/init.d/halow-collector /etc/init.d/halow-udp /etc/init.d/halow-cam /etc/init.d/halow-rtest

# 2. dashboard pages (login, nodes, camera, LED, relay test, campus map)
mkdir -p /www/halow
cp -r "$D"/www/halow/* /www/halow/
cp "$D"/cgi-bin/* /www/cgi-bin/
chmod +x /www/cgi-bin/sensor /www/cgi-bin/status /www/cgi-bin/node /www/cgi-bin/rtest /www/cgi-bin/led /www/cgi-bin/camera /www/cgi-bin/map
[ -f /www/index.html.orig ] || cp /www/index.html /www/index.html.orig
cp "$D/www/index.html" /www/index.html

# 3. map positions: default view = IIT (ISM) campus, kept across upgrades
[ -f /etc/halow/map.conf ] || echo "view|23.8150|86.4415|16" > /etc/halow/map.conf
grep -q "^/etc/halow/" /etc/sysupgrade.conf 2>/dev/null || echo "/etc/halow/" >> /etc/sysupgrade.conf

# 4. LuCI "Home" opens the dashboard
mkdir -p /www/luci-static/resources/view /usr/share/luci/menu.d
cp "$D/luci/halow-home.js" /www/luci-static/resources/view/halow-home.js
cp "$D/luci/luci-app-winds-dashboard.json" /usr/share/luci/menu.d/
ucode -e '
let fs = require("fs");
for (let f in fs.glob("/usr/share/luci/menu.d/*.json")) {
	let j = json(fs.readfile(f));
	if (type(j) != "object" || !j["admin/home"]) continue;
	if (!fs.access(f + ".orig")) fs.writefile(f + ".orig", fs.readfile(f));
	j["admin/home"].action = { type: "view", path: "halow-home" };
	fs.writefile(f, sprintf("%J", j));
}'
rm -rf /tmp/luci-indexcache* /tmp/luci-modulecache
/etc/init.d/rpcd restart

# 5. start everything now and on every boot
for s in halow-collector halow-udp halow-cam halow-rtest; do
	/etc/init.d/$s enable
	/etc/init.d/$s restart
done

echo "Installed. Open http://192.168.8.1/halow/ and press Ctrl+Shift+R."
