#!/usr/bin/lua
-- WiNDS Lab HaLow gateway: relay-test receiver (application layer, UDP port 5008).
-- Answers every test packet with an echo (so the node can measure round-trip time)
-- and counts uplink loss, jitter and throughput per node.
--   /tmp/halow/rtest-stats.json   live numbers for the dashboard
--   /tmp/halow/rtest-<ip>.csv     one line every 5 s, for the report
--   /tmp/halow/rtest-config       "<interval_ms> <size> <run> <epoch> <label>" (written by the rtest CGI)
local nixio = require "nixio"

local PORT = tonumber(arg[1]) or 5008
local DATA = os.getenv("HALOW_DATA") or "/tmp/halow"
local STATS = DATA .. "/rtest-stats.json"
local CFGF = DATA .. "/rtest-config"
local CSV_MAX = 20000

os.execute("mkdir -p " .. DATA)

local sock = assert(nixio.socket("inet", "dgram"))
sock:setopt("socket", "reuseaddr", 1)
pcall(function() sock:setopt("socket", "rcvbuf", 524288) end)
assert(sock:bind(nil, PORT))

local function u32(s, i) local a, b, c, d = s:byte(i, i + 3); return ((a * 256 + b) * 256 + c) * 256 + d end
local function u16(s, i) local a, b = s:byte(i, i + 1); return a * 256 + b end
local function be32(v) return string.char(math.floor(v / 16777216) % 256, math.floor(v / 65536) % 256, math.floor(v / 256) % 256, v % 256) end
local function be16(v) return string.char(math.floor(v / 256) % 256, v % 256) end
local function now_ms() local s, us = nixio.gettimeofday(); return s * 1000 + math.floor(us / 1000) end

-- test settings chosen on the dashboard
local cfg = { interval = 200, size = 200, run = 1, epoch = 1, label = "" }
local cfg_read = 0
local function read_cfg()
	local f = io.open(CFGF, "r")
	if not f then
		f = io.open(CFGF, "w")
		if f then f:write("200 200 1 1 -\n"); f:close() end
		return
	end
	local line = f:read("*l") or ""
	f:close()
	local i, s, r, e, l = line:match("^(%d+)%s+(%d+)%s+(%d+)%s+(%d+)%s*(.*)$")
	if i then
		cfg.interval, cfg.size, cfg.run = tonumber(i), tonumber(s), tonumber(r)
		cfg.epoch = tonumber(e) % 256
		if cfg.epoch == 0 then cfg.epoch = 1 end
		cfg.label = (l ~= "-" and l) or ""
	end
end

local nodes = {}

local function new_node(epoch)
	return { epoch = epoch, rx = 0, max_seq = 0, bytes = 0, dup = 0, t_first = 0, t_last = 0,
	         jitter = 0, prev_transit = nil, rssi = nil, rssi_sum = 0, rssi_n = 0, rssi_min = nil,
	         echo_rx = 0, rtt_sum = 0, rtt_min = 0, rtt_max = 0, rtt_last = 0, sent_at_echo = 0,
	         size = 0, buckets = {}, run = 1, last_seen = 0, csv_t = 0 }
end

local function thr_kbps(n, now_s)
	-- bits received in the last 5 complete seconds
	local b = 0
	for s = now_s - 5, now_s - 1 do b = b + (n.buckets[s] or 0) end
	return b * 8 / 5 / 1000
end

local function fmt(v, d) return string.format("%." .. d .. "f", v) end

local function summary(ip, n, now_s)
	local lost = math.max(0, n.max_seq - n.rx)
	local pdr = n.max_seq > 0 and 100 * n.rx / n.max_seq or 0
	local rt = n.sent_at_echo > 0 and math.min(100, 100 * n.echo_rx / n.sent_at_echo) or 0
	local rtt_avg = n.echo_rx > 0 and n.rtt_sum / n.echo_rx or 0
	local rssi_avg = n.rssi_n > 0 and n.rssi_sum / n.rssi_n or nil
	return {
		ip = ip, epoch = n.epoch, sent = n.max_seq, rx = n.rx, lost = lost, pdr = pdr, rt = rt,
		echo = n.echo_rx, rtt_avg = rtt_avg, rtt_min = n.rtt_min, rtt_max = n.rtt_max, rtt_last = n.rtt_last,
		jitter = n.jitter, thr = thr_kbps(n, now_s), rssi = n.rssi, rssi_avg = rssi_avg, rssi_min = n.rssi_min,
		size = n.size, run = n.run, dur = n.t_first > 0 and (n.t_last - n.t_first) / 1000 or 0, last = n.last_seen
	}
end

local last_write = 0
local function write_stats(now)
	local now_s = math.floor(now / 1000)
	local parts = {}
	for ip, n in pairs(nodes) do
		local s = summary(ip, n, now_s)
		local function num(v, d) return v == nil and "null" or fmt(v, d) end
		parts[#parts + 1] = string.format(
			'"%s":{"epoch":%d,"sent":%d,"rx":%d,"lost":%d,"pdr":%s,"rt_pdr":%s,"echo":%d,"rtt_avg":%s,"rtt_min":%d,' ..
			'"rtt_max":%d,"rtt_last":%d,"jitter":%s,"thr_kbps":%s,"rssi":%s,"rssi_avg":%s,"rssi_min":%s,"size":%d,' ..
			'"running":%d,"dur":%s,"last_ts":%d}',
			ip, s.epoch, s.sent, s.rx, s.lost, fmt(s.pdr, 2), fmt(s.rt, 2), s.echo, fmt(s.rtt_avg, 1), s.rtt_min,
			s.rtt_max, s.rtt_last, fmt(s.jitter, 2), fmt(s.thr, 2), num(s.rssi, 0), num(s.rssi_avg, 1), num(s.rssi_min, 0),
			s.size, s.run, fmt(s.dur, 1), s.last)
		-- CSV line every 5 s while the test runs
		if n.run == 1 and n.max_seq > 0 and now_s - n.csv_t >= 5 then
			n.csv_t = now_s
			local file = DATA .. "/rtest-" .. ip .. ".csv"
			local f = io.open(file, "r")
			local new = (f == nil)
			if f then f:close() end
			f = io.open(file, "a")
			if f then
				if new then f:write("time,label,run,sent,received,lost,uplink_pdr_pct,roundtrip_pdr_pct,rtt_avg_ms,rtt_min_ms,rtt_max_ms,jitter_ms,throughput_kbps,rssi_dbm,packet_bytes\n") end
				f:write(string.format("%s,%s,%d,%d,%d,%d,%s,%s,%s,%d,%d,%s,%s,%s,%d\n",
					os.date("%Y-%m-%d %H:%M:%S", now_s), (cfg.label:gsub(",", " ")), s.epoch, s.sent, s.rx, s.lost,
					fmt(s.pdr, 2), fmt(s.rt, 2), fmt(s.rtt_avg, 1), s.rtt_min, s.rtt_max, fmt(s.jitter, 2), fmt(s.thr, 2),
					s.rssi and tostring(s.rssi) or "", s.size))
				f:close()
			end
		end
	end
	local f = io.open(STATS .. ".tmp", "w")
	if f then
		f:write(string.format('{"cfg":{"interval":%d,"size":%d,"run":%d,"epoch":%d,"label":"%s"},"nodes":{%s}}\n',
			cfg.interval, cfg.size, cfg.run, cfg.epoch, cfg.label:gsub('[\\"]', ""), table.concat(parts, ",")))
		f:close()
		os.rename(STATS .. ".tmp", STATS)
	end
end

read_cfg()
write_stats(now_ms())

while true do
	local data, ip, port = sock:recvfrom(2048)
	local now = now_ms()
	if now - cfg_read >= 1000 then
		local old = cfg.epoch
		read_cfg()
		cfg_read = now
		if cfg.epoch ~= old then nodes = {} end    -- "Reset" pressed: new run for everybody
	end

	if data and ip and #data >= 32 and data:sub(1, 4) == "WRTS" then
		local epoch, flags, rssi = data:byte(5), data:byte(6), data:byte(7)
		local seq, t_node = u32(data, 9), u32(data, 13)

		-- echo first, so the round-trip time is not delayed by our bookkeeping
		sock:sendto("WRTE" .. be32(seq) .. be32(t_node) .. be16(cfg.interval) .. be16(cfg.size) ..
			string.char(cfg.epoch, cfg.run) .. "\0\0", ip, port)

		local n = nodes[ip]
		if not n or n.epoch ~= cfg.epoch then
			n = new_node(cfg.epoch); nodes[ip] = n
		end
		n.last_seen = os.time()
		n.run = flags % 2
		if rssi ~= 128 then
			local r = rssi >= 128 and rssi - 256 or rssi
			n.rssi = r; n.rssi_sum = n.rssi_sum + r; n.rssi_n = n.rssi_n + 1
			if not n.rssi_min or r < n.rssi_min then n.rssi_min = r end
		end

		-- a packet from an old run means the node restarted: start its numbers again
		if epoch ~= cfg.epoch then n.resync = true end

		-- count only real test packets of the current run
		if epoch == cfg.epoch and flags % 2 == 1 and seq > 0 then
			if n.resync then
				n = new_node(cfg.epoch); nodes[ip] = n; n.last_seen = os.time(); n.run = 1
			end
			n.seen = n.seen or {}
			if n.seen[seq] then
				n.dup = n.dup + 1
			else
				n.seen[seq] = true
				n.seen[seq - 200] = nil
				n.rx = n.rx + 1
				if seq > n.max_seq then n.max_seq = seq end
				n.bytes = n.bytes + #data
				n.size = #data
				local s = math.floor(now / 1000)
				n.buckets[s] = (n.buckets[s] or 0) + #data
				n.buckets[s - 10] = nil
				if n.t_first == 0 then n.t_first = now end
				n.t_last = now
				-- RFC 3550 inter-arrival jitter (clock offset between node and gateway cancels out)
				local transit = now - t_node
				if n.prev_transit then
					local d = math.abs(transit - n.prev_transit)
					if d < 60000 then n.jitter = n.jitter + (d - n.jitter) / 16 end
				end
				n.prev_transit = transit
				-- round-trip numbers measured by the node
				n.echo_rx, n.rtt_sum = u32(data, 17), u32(data, 21)
				n.rtt_min, n.rtt_max, n.rtt_last = u16(data, 25), u16(data, 27), u16(data, 29)
				n.sent_at_echo = math.max(0, seq - 1)
			end
		end
	end

	if now - last_write >= 1000 then
		last_write = now
		write_stats(now)
		-- keep the CSV files from filling the RAM disk
		for ip in pairs(nodes) do
			local file = DATA .. "/rtest-" .. ip .. ".csv"
			local f = io.open(file, "r")
			if f then
				local size = f:seek("end"); f:close()
				if size and size > CSV_MAX * 120 then
					os.execute("tail -n " .. CSV_MAX .. " '" .. file .. "' > '" .. file .. ".tmp' && mv '" .. file .. ".tmp' '" .. file .. "'")
				end
			end
		end
	end
end
