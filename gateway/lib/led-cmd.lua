#!/usr/bin/lua
-- WiNDS Lab HaLow gateway: send one LED command to a node and wait for its ACK.
--   lua led-cmd.lua <node-ip> <on|off|blink|status> [port]
-- Protocol (UDP, application layer):
--   gateway -> node : LED;id=<n>;cmd=<on|off|blink|status>
--   node -> gateway : ACK;id=<n>;led=<0|1>;mode=<0 off|1 on|2 blink>
-- Up to 3 tries, 500 ms each. Prints JSON and keeps counters in /tmp/halow/led-<ip>.txt
local nixio = require "nixio"

local ip, cmd = arg[1], arg[2]
local PORT = tonumber(arg[3]) or 5009
local DATA = os.getenv("HALOW_DATA") or "/tmp/halow"
local FILE = DATA .. "/led-" .. ip .. ".txt"
local TRIES, WAIT_MS = 3, 500

local function now_ms() local s, us = nixio.gettimeofday(); return s * 1000 + math.floor(us / 1000) end

-- counters: sent acked failed retries mode last_rtt last_tries last_ts lit
local st = { 0, 0, 0, 0, 0, -1, 0, 0, 0 }
local f = io.open(FILE, "r")
if f then
	local i = 1
	for v in (f:read("*l") or ""):gmatch("%-?%d+") do st[i] = tonumber(v); i = i + 1 end
	f:close()
end

math.randomseed(now_ms() % 100000)
local id = tostring(math.random(10000, 99999))
local sock = assert(nixio.socket("inet", "dgram"))
sock:connect(ip, PORT)

local ok, rtt, tries, state, lit = false, -1, 0, nil, 0
for t = 1, TRIES do
	tries = t
	local t0 = now_ms()
	sock:send("LED;id=" .. id .. ";cmd=" .. cmd)
	while true do
		local left = t0 + WAIT_MS - now_ms()
		if left <= 0 then break end
		local n = nixio.poll({ { fd = sock, events = nixio.poll_flags("in") } }, left)
		if not n or n <= 0 then break end
		local d = sock:recv(256)
		if d and d:sub(1, 4) == "ACK;" and d:match("id=([^;]+)") == id then
			ok, rtt = true, now_ms() - t0
			state = tonumber(d:match("mode=(%d)"))
			lit = tonumber(d:match("led=(%d)")) or 0
			break
		end
		if not d then break end
	end
	if ok then break end
end
sock:close()

st[1] = st[1] + 1
if ok then
	st[2] = st[2] + 1
	st[5], st[6], st[9] = state or st[5], rtt, lit
else
	st[3] = st[3] + 1
end
st[4] = st[4] + (tries - 1)
st[7], st[8] = tries, os.time()

f = io.open(FILE .. ".tmp", "w")
if f then f:write(table.concat(st, " "), "\n"); f:close(); os.rename(FILE .. ".tmp", FILE) end

print(string.format('{"ok":%s,"cmd":"%s","mode":%d,"rtt_ms":%d,"tries":%d,"sent":%d,"acked":%d,"failed":%d,"retries":%d,"last_ts":%d,"lit":%d}',
	ok and "true" or "false", cmd, st[5], ok and rtt or -1, tries, st[1], st[2], st[3], st[4], st[8], st[9]))
