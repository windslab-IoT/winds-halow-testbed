# WiNDS Lab – Wi-Fi HaLow (IEEE 802.11ah) IoT Testbed

Wireless Networks and Distributed Systems Lab (WiNDS), IIT (ISM) Dhanbad.

A small Wi-Fi HaLow testbed with a web dashboard that runs on the gateway. It shows sensor data, camera images, relay-test statistics, a remote LED control and a campus map of all devices.

**Live demo:** https://windslab-iot.github.io/winds-halow-testbed/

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
lorawan/     LoRaWAN testbed (IN865): node programs, LR1262 IN865 firmware, live web page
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

The board runs the Morse Micro **EKH05-Demo** example (MM-IoT CMSIS pack 1.11.0, `HaLow_example_spi`). The scripts copy each `.c` file into the project and patch `peripherals.c` so the task starts on boot. Run them on the PC, **in this order**:

```bash
cd firmware
bash apply_cam.sh      # camera        -> UDP 5006
bash apply_temp.sh     # temperature   -> UDP 5005
bash apply_rtest.sh    # relay test    -> UDP 5008
bash apply_led.sh      # LED on PE10   <- UDP 5009
bash fix_sockets.sh    # lwIP limits: MEMP_NUM_UDP_PCB / MEMP_NUM_NETCONN = 10
```

Each script checks whether its part is already there, so running it again is safe. Then in STM32CubeIDE: **Clean, Build, Flash**. Without `fix_sockets.sh` the board prints `socket() failed`, because the default lwIP limit is 5 UDP sockets.

The campus map needs no firmware; it runs only on the gateway.

Wi-Fi settings (SSID / password / IP) live in the project's own `configs.c`. **They are not stored in this repository.**

## LoRaWAN testbed (IN865)

The lab also has a small LoRaWAN setup: two end nodes (Elecrow RA-08H and LR1262 boards) send data
through a Dragino LPS8N gateway to The Things Network on the India band (865–867 MHz). The LR1262 board
runs our own rebuilt IN865 firmware, and a live web page shows each node join and send in real time.
Everything is in [`lorawan/`](lorawan/README.md).

## Every time the testbed is powered on

1. Switch on the EKH19, wait 2 min. Switch on the EKH01, wait 1 min. Plug in the board.
2. On the laptop run `bash scripts/halow_start.sh`. It sets the gateway clock (the EKH19 has no battery clock), restarts the receivers and shows the mesh link.
3. Open http://192.168.8.1/halow/ and press Ctrl+Shift+R.

Before switching off, run `bash scripts/halow_save.sh` if you want to keep the results. The gateway keeps logs in RAM only.

## Note

The dashboard needs the EKH19 gateway: it reads live data from the gateway's own scripts. It is **not** a website that can be hosted on GitHub Pages.
