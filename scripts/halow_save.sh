#!/bin/bash
# WiNDS Lab - save the relay-test results from the gateway to the laptop.
# Run BEFORE switching the EKH19 off (its logs are kept in memory only):
#     bash ~/halow_save.sh
GW=root@192.168.8.1
DIR=~/relay_results
STAMP=$(date +%Y%m%d_%H%M)
mkdir -p "$DIR"

ssh -o ConnectTimeout=5 $GW "cd /tmp/halow && tar czf - rtest-*.csv rtest-stats.json cam-stats.json udp-stats.json sensor.log 2>/dev/null" > "$DIR/halow_logs_$STAMP.tar.gz" || { echo "Could not reach the EKH19"; exit 1; }
mkdir -p "$DIR/$STAMP" && tar xzf "$DIR/halow_logs_$STAMP.tar.gz" -C "$DIR/$STAMP"
echo "Saved to $DIR/$STAMP :"
ls -l "$DIR/$STAMP"
for f in "$DIR/$STAMP"/rtest-*.csv; do [ -f "$f" ] && echo "$(basename "$f"): $(($(wc -l < "$f") - 1)) log lines"; done
