#!/usr/bin/lua
-- WiNDS Lab HaLow gateway: UDP receiver for sensor nodes.
-- Each datagram is one reading, e.g.  id=ekh05-01;seq=42;temp=24.6;hum=54.2;t_sht40=26.5
-- * readings with a temperature are appended to /tmp/halow/sensor.log ("ts ip id temp hum seq"),
--   the same file the dashboard already reads;
-- * per-node packet counters (received / lost, from the sequence numbers) are kept in
--   /tmp/halow/udp-stats.json.
local nixio = require "nixio"

local PORT = tonumber(arg[1]) or 5005
local DATA = os.getenv("HALOW_DATA") or "/tmp/halow"
local LOG = DATA .. "/sensor.log"
local STATS = DATA .. "/udp-stats.json"
local KEEP = 2200

os.execute("mkdir -p " .. DATA)

local sock = assert(nixio.socket("inet", "dgram"))
sock:setopt("socket", "reuseaddr", 1)
assert(sock:bind(nil, PORT))

local stats, writes = {}, 0

local function num(v)
	if v and v:match("^%-?%d+%.?%d*$") then return v end
	return nil
end

local function trim_log()
	local lines = {}
	local f = io.open(LOG, "r")
	if not f then return end
	for l in f:lines() do lines[#lines + 1] = l end
	f:close()
	if #lines <= KEEP then return end
	f = io.open(LOG .. ".tmp", "w")
	for i = #lines - KEEP + 1, #lines do f:write(lines[i], "\n") end
	f:close()
	os.rename(LOG .. ".tmp", LOG)
end

local function save_stats()
	local parts = {}
	for ip, s in pairs(stats) do
		parts[#parts + 1] = string.format(
			'"%s":{"id":"%s","received":%d,"lost":%d,"last_seq":%d,"last_ts":%d}',
			ip, s.id, s.received, s.lost, s.last_seq, s.last_ts)
	end
	local f = io.open(STATS .. ".tmp", "w")
	f:write("{", table.concat(parts, ","), "}\n")
	f:close()
	os.rename(STATS .. ".tmp", STATS)
end

while true do
	local data, ip = sock:recvfrom(512)
	if data and ip then
		local kv = {}
		for k, v in data:gmatch("([%w_]+)=([^;]*)") do kv[k] = v end
		local id = (kv.id or "-"):gsub("[^%w_%-]", ""):sub(1, 32)
		if id == "" then id = "-" end
		local seq = tonumber(kv.seq)
		local now = os.time()

		-- packet counters per node (sequence number restarts when a node reboots)
		local s = stats[ip]
		if not s or not seq or seq <= s.last_seq then
			s = { id = id, received = 0, lost = 0, last_seq = (seq or 1) - 1, last_ts = now }
			stats[ip] = s
		end
		if seq and seq > s.last_seq + 1 then s.lost = s.lost + (seq - s.last_seq - 1) end
		s.received = s.received + 1
		s.last_seq = seq or s.last_seq + 1
		s.last_ts = now
		s.id = id
		save_stats()

		-- reading for the dashboard
		local temp = num(kv.temp)
		if temp then
			local f = io.open(LOG, "a")
			if f then
				f:write(string.format("%d %s %s %s %s %s\n", now, ip, id, temp, num(kv.hum) or "-", seq or "-"))
				f:close()
			end
			writes = writes + 1
			if writes % 100 == 0 then trim_log() end
		end
	end
end
