#!/bin/sh
# Stop charge-limit (its fail-safe re-enables charging), watch the gauge for 60 s, then start it again.
P=/sys/class/power_supply/bq28z610-0
systemctl stop charge-limit
for t in 10 20 30 40 50 60; do sleep 10; echo "t+$t I=$(cat $P/current_now) uA V=$(cat $P/voltage_now) status=$(cat $P/status) cap=$(cat $P/capacity) usbI=$(cat /sys/class/power_supply/tcpm-source-psy-*/current_now)"; done
systemctl start charge-limit; sleep 3; journalctl -u charge-limit -n 3 --no-pager | tail -3
