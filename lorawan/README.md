# WiNDS Lab — LoRaWAN Testbed (India band IN865)

A simple LoRaWAN setup that shows how end nodes connect to a gateway and send data to
The Things Network (TTN), with a live web page that shows each node join and send in real time.

```
 End nodes                LoRa radio            Gateway              Internet           Network server        Live page
 RA-08H node    ─┐        865–867 MHz                                                  The Things Network    live_dashboard.py
 LR1262 node    ─┴──────────────────────────▶  Dragino LPS8N  ───────────────────────▶  (eu1 cluster)   ───▶  http://localhost:8080
                                               (winds-lab-lora)   phone hotspot
```

## Hardware

| Part | Model | Role | TTN ID |
|---|---|---|---|
| Indoor gateway | Dragino LPS8N | LoRaWAN gateway, frequency plan *India 865–867 MHz* | `winds-lab-lora` |
| Outdoor gateway | Dragino DLOS8N | Second gateway (outdoor), same plan | `winds-lab-lora-outdoor` |
| Node 1 | Elecrow LoRa RA-08H board (RP2040 + Ai-Thinker RA-08H, IN865 firmware, TFT screen) | End node | `ra08h-node-1` |
| Node 2 | Elecrow LoRaWAN LR1262 board (RP2040 + LR1262 module = STM32WLE5CC, TFT screen) | End node, **runs our own rebuilt IN865 firmware** | `lr1262-node-2` |

- TTN application: `winds-lora-app` on the **eu1** cluster (`eu1.cloud.thethings.network`).
- Both nodes join by **OTAA** (LoRaWAN 1.0.3). Every 60 s each node sends 4 bytes: a counter and the RP2040 chip temperature.
- The gateways use a phone hotspot, because the college network blocks UDP port 1700 (Semtech packet forwarder).

## Folder contents

| Folder | What it is |
|---|---|
| `nodes/winds_lora_node/` | Arduino program for the **RA-08H** node: auto-join, send every minute, status on its screen |
| `nodes/winds_lr1262_node/` | Arduino program for the **LR1262** node: same behaviour, using our firmware's AT commands |
| `tools/lr1262_bridge/` | USB ↔ module serial bridge, to type AT commands to the LR1262 module by hand |
| `firmware/lr1262_in865_v4.hex` | Ready-to-flash **IN865** firmware for the LR1262 module |
| `firmware/LR1262_IN865/` | Source of that firmware (ST LoRaWAN_AT_Slave, STM32CubeWL v1.2.0, changed for IN865 and this module) |
| `firmware/lr1262_in865_changes.patch` | Exactly what was changed compared with ST's original LoRaWAN_AT_Slave |
| `live_dashboard/` | Live web page: shows each node **join** and every **uplink** in real time (TTN MQTT + Storage) |

## 1. TTN payload formatter (application → Payload formatters → Uplink → Custom JavaScript)

```javascript
function decodeUplink(input) {
  var b = input.bytes;
  if (b.length !== 4) return { data: {} };
  var t = (b[2] << 8) | b[3];
  if (t & 0x8000) t -= 0x10000;
  return { data: { counter: (b[0] << 8) | b[1], temperature: t / 10 } };
}
```

## 2. Node programs (Arduino IDE)

- Board: **Raspberry Pi Pico** (Earle Philhower RP2040 core). Library: *Adafruit ST7735 and ST7789*.
- Upload: hold the RP2040 **BOOT** button while plugging in USB, then press Upload.
- The OTAA keys are stored inside each LoRa module (set once with AT commands), so they are **not** in this repository.
- Screen shows: status (JOINING / ONLINE), messages sent / confirmed, frequency + data rate, RSSI/SNR, temperature, countdown.

## 3. LR1262 module: IN865 firmware

Elecrow's firmware for the LR1262 module only has EU868 and US915, and no AT command to set channel
frequencies, so it cannot work in India (865–867 MHz). We rebuilt ST's LoRaWAN AT firmware with:

- region **IN865** (`REGION_IN865`, `ACTIVE_REGION = LORAMAC_REGION_IN865`)
- the module's radio wiring: RF switch **PB8 = RX, PB12 = TX**, PA output RFO_HP (max 22 dBm)
- **TCXO mode on** (without it every join failed with `MAC txTimeOut`) and DC-DC on
- Elecrow-style AT command names (`AT+DevEui`, `AT+AppEui`, `AT+AppKey`, …, `AT+SAVE`)
- a new command `AT+RBI=<TCXO>:<DCDC>:<SWAP>:<LPPA>:<PB0>` to change radio options without rebuilding

### Flashing without soldering (SWD through the board's own RP2040)

1. Load Raspberry Pi **debugprobe_on_pico.uf2** onto the board's RP2040 (hold BOOT, plug in, copy the file to the RPI-RP2 drive).
2. Wire RP2040 **GP2 → SWCLK** and **GP3 → SWDIO**. On the LR1262 module these are pads 5 and 11 of the right-hand edge (antenna connector top-left). Hold the wire tips on the pads by hand.
3. Keep the module awake: hold the module's BOOT button while plugging in USB.
4. Back up the original firmware first, then flash (OpenOCD 0.12; the loop retries if a wire slips):

```bash
# backup (256 KB)
until sudo openocd -f interface/cmsis-dap.cfg -c "adapter speed 100" -f target/stm32wlx.cfg \
  -c "init; halt; flash read_bank 0 lr1262_original.bin; exit"; do sleep 1; done

# flash IN865 firmware
until sudo openocd -f interface/cmsis-dap.cfg -c "adapter speed 100" -f target/stm32wlx.cfg \
  -c "init; halt; flash write_image erase lr1262_in865_v4.hex; verify_image lr1262_in865_v4.hex; exit"; do sleep 1; done
```

5. Load the node program (`nodes/winds_lr1262_node`) back onto the RP2040.

### Setting the keys (once, through `tools/lr1262_bridge`, 9600 baud)

```
AT+DevEui=00:80:E1:15:xx:xx:xx:xx
AT+AppEui=01:01:01:01:01:01:01:01
AT+AppKey=<16 bytes from TTN, a colon between every byte>
AT+JOIN=1
```
Type one command per line. Expected: `TX on freq 865062500 Hz ...`, `MAC txDone`, `+EVT:JOINED`.

### Building the firmware from source

Copy `firmware/LR1262_IN865` into **STM32CubeWL v1.2.0** at
`Projects/NUCLEO-WL55JC/Applications/LoRaWAN/`, then with arm-none-eabi-gcc:
```bash
cd Projects/NUCLEO-WL55JC/Applications/LoRaWAN/LR1262_IN865
rm -rf build && make
```
(Always clean first: the Makefile does not track header changes.)

## 4. Live page

```bash
sudo apt install python3-paho-mqtt
cd live_dashboard
export TTN_KEY="NNSXS...."     # TTN API key with the right "Read application traffic (uplink and downlink)"
python3 live_dashboard.py --port 8080 --no-history
```
Open http://localhost:8080. Power on a node: it appears with **JOINED**, then a dot travels
node → gateway → TTN for every message. A node silent for 3 minutes turns OFFLINE.

Never commit the API key; give it only through the `TTN_KEY` environment variable.

## Results (Dec 2026)

- Both nodes joined TTN through `winds-lab-lora` on IN865 and send every minute.
- RSSI −9 … −36 dBm, SNR 10 … 14 dB at the indoor gateway (nodes in the same lab).
- First message after a join goes out at SF9–SF12; TTN's ADR then moves the node to SF7.
- Channels change between messages within 865.0625 – 866.785 MHz.

## Credits

Firmware based on ST STM32CubeWL v1.2.0 (LoRaWAN_AT_Slave, LoRaMAC-node), under their original licences.
