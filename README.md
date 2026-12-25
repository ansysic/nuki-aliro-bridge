# nuki-aliro-bridge

Unlock your **Nuki Smart Lock** with an iPhone (Apple Wallet) using the open **Aliro** NFC standard — built with ~€37 of off-the-shelf hardware and running completely locally over BLE.

An ESP32-S3 pairs with Apple Home via Matter to receive your Aliro credentials, verifies your phone over NFC via a PN532 reader, and sends the unlock command directly to your Nuki lock — no cloud, no hub subscription, and no soldering mod on the NFC module required.

> **Easy Setup with AI Agents:** You don't need to be an embedded or ESP-IDF expert to get this running. Just point your AI coding agent to this repo and let it walk you through wiring, building, flashing, and customizing it for your setup — with an AI agent, it's a breeze.

## How it works

```
iPhone <-- NFC (Aliro) --> PN532 <-- UART --> ESP32-S3 <-- BLE --> Nuki
                                                 └── Wi-Fi (Matter) --> Apple Home
```

- **100% local:** Unlocking needs neither Wi-Fi nor internet (only the first tap of a new key may need both, to check the time). Apple Home is only used to issue and revoke Wallet keys.
- **Fast:** Starts connecting to the Nuki as soon as a phone is detected and sends the unlock command once verified (~1.1 s until the Nuki accepts the command).
- **Battery-friendly:** Zero BLE traffic to the Nuki while idle.

## Hardware

Built and tested with off-the-shelf parts from [BerryBase](https://www.berrybase.de/en/) (other ESP32-S3 boards and UART PN532 modules work too):

| Component | Notes | Example Link |
|---|---|---|
| **Seeed Studio XIAO ESP32-S3** | 8 MB Flash, 8 MB PSRAM, external 2.4 GHz antenna included *(also available pre-soldered)* | [BerryBase (`SE-113991114`)](https://www.berrybase.de/en/seeed-studio-xiao-esp32-s3-wifi-ble-5.0-240mhz-dual-core-8mb-ram-smd-design-14-a-deep-sleep) |
| **Seeed Studio Grove – NFC (PN532)** | Separate PCB antenna, used over default **UART** (no solder mod needed) | [BerryBase (`SE-113020006`)](https://www.berrybase.de/en/seeed-grove-nfc-pn532) |
| **Grove to 4-Pin Female Dupont Cable** | Connects the NFC module directly to the XIAO | [BerryBase (`SE-110990028`)](https://www.berrybase.de/en/seeed-grove-adapter-cable-4-pin-dupont-female-4-pin-grove-male-pack-of-5) |

Also required: a **Nuki Smart Lock** (tested with Nuki 2.0) and an **Apple Home Hub** (HomePod or Apple TV).

## Wiring & Quick Start

| NFC Module | Grove Cable | XIAO ESP32-S3 |
|---|---|---|
| GND | Black | `GND` |
| VCC | Red | `3V3` |
| RX | White | `D9` (GPIO8) |
| TX | Yellow | `D8` (GPIO7) |

1. Install [ESP-IDF 6.1](https://docs.espressif.com/projects/esp-idf/en/v6.1.1/esp32s3/get-started/index.html), connect the XIAO via USB-C, attach its antenna, and run `idf.py build flash monitor`.
2. Scan the Matter QR code printed in the console with **Apple Home** and accept the home key.
3. Put your **Nuki** into pairing mode (hold button 5–10 s) while the XIAO is nearby (LED flashes once per second).
4. With the door open and a physical key in hand, tap your iPhone to the NFC antenna. *(By default this unlocks and pulls the latch — configurable via `idf.py menuconfig`.)*

See [AGENTS.md](AGENTS.md) for LED status codes, configuration options, and setup details.

## Status messages

Starts, openings and failures can go to a syslog server in your network: let the name `syslog.internal` point to it in your router. They are unencrypted and tell when the door was opened. Without that name, nothing is sent. The server can also be set in `idf.py menuconfig`, an empty value turns it off.

## Updates

The bridge can install signed releases from this repo by itself and falls back to the old version if a new one does not work. **Off by default:** whoever publishes the updates can change what happens at your door. Turn it on in `idf.py menuconfig`, or publish your own (see [AGENTS.md](AGENTS.md)).

## Security & Disclaimer

- Mount the ESP32 **indoors** — keys and Wi-Fi credentials are stored unencrypted in flash. The external NFC module stores no keys.
- Only verified NFC taps open the door (Home app / Siri controls do not unlock).
- Apple Home does **not** show whether the door is really locked: the bridge only opens, it never locks. Use the Nuki app or its auto lock for that.
- Hobby project without security audit or certification — always keep a physical backup key.

## License

[Apache 2.0](LICENSE). Based on Espressif's `esp-matter` `door_lock` example (CC0) and `esp_aliro_lib` (Apache 2.0). Not affiliated with Nuki, Apple, Espressif, Seeed, or the Connectivity Standards Alliance.
