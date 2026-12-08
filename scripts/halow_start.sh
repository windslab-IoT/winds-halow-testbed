#!/bin/bash
# WiNDS Lab - start-up check after the testbed was switched off.
# Run on the laptop:  bash ~/halow_start.sh
echo "1) Checking laptop route to HaLow network..."
ip route | grep -q "192.168.12.0/24" || sudo ip route add 192.168.12.0/24 via 192.168.8.1 dev enp5s0

echo "2) Waiting for gateway (EKH19)..."
until ping -c1 -W1 192.168.8.1 >/dev/null 2>&1; do sleep 2; done
echo "   Gateway is up."

NOW=$(date '+%Y-%m-%d %H:%M:%S')
echo "3) Setting gateway clock + restarting receivers (enter gateway password)..."
ssh root@192.168.8.1 "date -s '$NOW' >/dev/null; echo -n 'Gateway time: '; date;
  /etc/init.d/halow-udp restart; /etc/init.d/halow-cam restart;
  echo '--- Relay (mesh peer) ---';
  iw dev wlan0 station dump | grep -E 'Station|signal:|inactive'"

echo
echo "4) Open http://192.168.8.1/halow/ and press Ctrl+Shift+R"
