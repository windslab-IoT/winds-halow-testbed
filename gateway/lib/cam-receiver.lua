#!/usr/bin/lua
-- WiNDS Lab HaLow gateway: UDP receiver for camera frames (application layer).
-- Every JPEG is split by the node into numbered datagrams:
--   "WCAM" | frame_id u32 | chunk_idx u16 | n_chunks u16 | total_len u32 | payload
-- Complete pictures are saved as /tmp/halow/cam-<ip>.jpg, counters go to
-- /tmp/halow/cam-stats.json (frames complete / incomplete / missed, chunks lost).
local nixio = require "nixio"

local PORT = tonumber(arg[1]) or 5006
local DATA = os.getenv("HALOW_DATA") or "/tmp/halow"
local STATS = DATA .. "/cam-stats.json"

os.execute("mkdir -p " .. DATA)

local sock = assert(nixio.socket("inet", "dgram"))
sock:setopt("socket", "reuseaddr", 1)
pcall(function() sock:setopt("socket", "rcvbuf", 524288) end)
assert(sock:bind(nil, PORT))

local function u32(s, i) local a, b, c, d = s:byte(i, i + 3); return ((a * 256 + b) * 256 + c) * 256 + d end
local function u16(s, i) local a, b = s:byte(i, i + 1); return a * 256 + b end
local function now_ms() local s, us = nixio.gettimeofday(); return s * 1000 + math.floor(us / 1000) end

local nodes = {}

local function save_stats()
	local parts = {}
	for ip, n in pairs(nodes) do
		parts[#parts + 1] = string.format(
			'"%s":{"frames_ok":%d,"frames_bad":%d,"frames_missed":%d,"chunks_rx":%d,"chunks_lost":%d,' ..
			'"last_frame":%d,"last_size":%d,"last_ts":%d,"last_ms":%d,"last_chunks":%d}',
			ip, n.frames_ok, n.frames_bad, n.frames_missed, n.chunks_rx, n.chunks_lost,
			n.last_frame, n.last_size, n.last_ts, n.last_ms, n.last_chunks)
	end
	local f = io.open(STATS .. ".tmp", "w")
	if not f then return end
	f:write("{", table.concat(parts, ","), "}\n")
	f:close()
	os.rename(STATS .. ".tmp", STATS)
end

-- the frame being received ends without all chunks (a newer frame started)
local function close_incomplete(n)
	local c = n.cur
	if c and not c.done then
		n.frames_bad = n.frames_bad + 1
		n.chunks_lost = n.chunks_lost + (c.n - c.got)
	end
end

while true do
	local data, ip = sock:recvfrom(2048)
	if data and ip and #data >= 16 and data:sub(1, 4) == "WCAM" then
		local fid, idx, cnt, total = u32(data, 5), u16(data, 9), u16(data, 11), u32(data, 13)
		if cnt > 0 and cnt <= 1024 and idx < cnt and total > 0 then
			local n = nodes[ip]
			if not n then
				n = { frames_ok = 0, frames_bad = 0, frames_missed = 0, chunks_rx = 0, chunks_lost = 0,
				      last_frame = 0, last_size = 0, last_ts = 0, last_ms = 0, last_chunks = 0 }
				nodes[ip] = n
			end

			if not n.cur or fid ~= n.cur.id then
				if n.cur then
					close_incomplete(n)
					-- whole frames that never arrived (node numbers frames 1, 2, 3, ...)
					if fid > n.cur.id + 1 then n.frames_missed = n.frames_missed + (fid - n.cur.id - 1) end
					-- fid < old id: the node restarted, just start counting again
				end
				n.cur = { id = fid, n = cnt, total = total, got = 0, parts = {}, t0 = now_ms(), done = false }
				save_stats()
			end

			local c = n.cur
			if not c.done and not c.parts[idx] then
				c.parts[idx] = data:sub(17)
				c.got = c.got + 1
				n.chunks_rx = n.chunks_rx + 1
				if c.got == c.n then
					local buf = {}
					for i = 0, c.n - 1 do buf[#buf + 1] = c.parts[i] end
					local jpg = table.concat(buf)
					c.done, c.parts = true, nil
					if #jpg == c.total then
						local file = DATA .. "/cam-" .. ip .. ".jpg"
						local f = io.open(file .. ".tmp", "wb")
						if f then f:write(jpg); f:close(); os.rename(file .. ".tmp", file) end
						n.frames_ok = n.frames_ok + 1
						n.last_frame, n.last_size, n.last_ts = fid, #jpg, os.time()
						n.last_ms, n.last_chunks = now_ms() - c.t0, c.n
					else
						n.frames_bad = n.frames_bad + 1
					end
					save_stats()
				end
			end
		end
	end
end
