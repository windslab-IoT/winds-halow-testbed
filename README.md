# WiNDS Lab – Wi-Fi HaLow (IEEE 802.11ah) IoT Testbed

Wireless Networks and Distributed Systems Lab (WiNDS), IIT (ISM) Dhanbad.

A small Wi-Fi HaLow testbed with a web dashboard that runs on the gateway. It shows sensor data, camera images, relay-test statistics, a remote LED control and a campus map of all devices.

![Login page](docs/login.png)

## Network

```
 Laptop ──Ethernet── EKH19 gateway ~~~ HaLow mesh ~~~ EKH01 relay ~~~ HaLow ~~~ EKH05 board(s)
192.168.8.x        192.168.8.1 / 192.168.12.1      192.168.12.2               192.168.12.10x
```

| Device | Role |
|---|---|
| **EKH19** (GL-MT3000 + Morse Micro, OpenWrt) | Gateway: mesh gate, HaLow AP, DHCP, **runs the dashboard** |
| **EKH01** (Morse Micro OpenWrt) | Relay: 802.11s mesh point + its own HaLow AP |
| **EKH05** (MM6108 + STM32U585) | Sensor node: temperature, camera, relay-test traffic, LED |

HaLow channel 28 (916 MHz), 8 MHz bandwidth, US band.

## What the dashboard shows

| Feature | UDP port | Gateway files | Board firmware |
|---|---|---|---|
| Temperature / humidity | 5005 | `lib/udp-receiver.lua`, `cgi-bin/sensor` | `winds_temp_udp.c` |
| Camera images | 5006 | `lib/cam-receiver.lua`, `cgi-bin/camera` | `winds_cam_udp.c` |
| Relay test (loss, jitter, throughput, path) | 5008 | `lib/rtest-receiver.lua`, `cgi-bin/rtest` | `winds_rtest.c` |
| Remote LED (on / off / blink) | 5009 | `lib/led-cmd.lua`, `cgi-bin/led` | `winds_led.c` |
| IIT (ISM) campus map | – | `cgi-bin/map`, `www/halow/leaflet/` | – |
| Link & node status | – | `lib/collector.sh`, `lib/relay.sh`, `cgi-bin/status`, `cgi-bin/node` | – |

Packet loss is counted from gaps in sequence numbers. Jitter is computed as in RFC 3550.

## Folder layout

```
gateway/     everything that runs on the EKH19 (install.sh installs it all)
firmware/    C files + patch scripts for the EKH05 board project (MM-IoT-SDK)
extras/bell/ remote bell actuator (not installed yet; shares pin PE10 with the LED)
scripts/     laptop helpers: halow_start.sh (after power-on), halow_save.sh (save results)
docs/        screenshots
```

## Install on the gateway

From the laptop (connected to the EKH19 by Ethernet):

```bash
scp -O -r gateway root@192.168.8.1:/tmp/winds
ssh root@192.168.8.1 "sh /tmp/winds/install.sh"
```

Then open **http://192.168.8.1/halow/** and sign in with the gateway's root password.

The laptop needs a route to the HaLow network once:
```bash
sudo ip route add 192.168.12.0/24 via 192.168.8.1 dev enp5s0
```

## Board firmware (EKH05)

Each `apply_*.sh` script patches the board project so the matching `.c` file starts on boot.

- Copy the `.c` files into the project's `src/` folder.
- Run the `apply_*.sh` scripts.
- Run `fix_sockets.sh`. It raises the lwIP UDP socket limit; without it, the sensor fails with `socket() failed`.
- Clean, build and flash.

Wi-Fi settings (SSID / password / IP) live in the project's own `configs.c`. **They are not stored in this repository.**

## Every time the testbed is powered on

1. Switch on the EKH19, wait 2 min. Switch on the EKH01, wait 1 min. Plug in the board.
2. On the laptop run `bash scripts/halow_start.sh`. It sets the gateway clock (the EKH19 has no battery clock), restarts the receivers and shows the mesh link.
3. Open http://192.168.8.1/halow/ and press Ctrl+Shift+R.

Before switching off, run `bash scripts/halow_save.sh` if you want to keep the results. The gateway keeps logs in RAM only.

## Note

The dashboard needs the EKH19 gateway: it reads live data from the gateway's own scripts. It is **not** a website that can be hosted on GitHub Pages.
