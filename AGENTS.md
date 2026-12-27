# Notes for AI agents

This firmware opens a real front door.

## Helping someone set it up

1. Ask which board, NFC module and Nuki model they have and whether the door has a handle or a knob outside. Knob: keep *Pull the latch*. Handle: turn it off (`idf.py menuconfig` → *Nuki Aliro Bridge*; pins and minimum BLE RSSI are also there).
2. Check the wiring with them **before** power is applied: GND→black→GND, VCC→red→3V3 (not 5V), RX→white→D9 (GPIO8), TX→yellow→D8 (GPIO7). Remind them to attach the 2.4 GHz antenna away from the NFC antenna and avoid metal directly in front of or behind the NFC antenna.
3. Build with ESP-IDF 6.1 (tested with 6.1.1), flash, then watch the console for `NFC module ready`.
4. Let them scan the Matter QR/setup code from the console in Apple Home (unverified accessory warning is expected). Do not send the code or the QR content to any online service.
5. Pair the Nuki (hold the Nuki button 5–10 s once the XIAO LED flashes ~1/s; make sure button pairing is enabled in the Nuki app), then test with the door open and a physical key in hand.

**Never trigger a lock movement yourself.** The person has to stand at the door and know that it will open.

## LED signals & troubleshooting

| LED | Meaning |
|---|---|
| short flash, ~1/s | Nuki in range, not paired yet |
| fast flicker | paired |
| two medium flashes | Nuki state read |
| on for 5 seconds | key accepted |
| three long flashes | pairing or opening failed |

- The console prints the result of the last opening on every restart, so door tests can be inspected back at the desk.
- Apple Home always shows the lock as locked, except for a few seconds after an opening. It does not know the real state of the Nuki.
- **Start over:** Removing the lock in Apple Home deletes Wallet keys while keeping the Nuki pairing. `idf.py erase-flash` wipes everything (including the random Matter setup code); also remove *Aliro Bridge* in the Nuki app.

## Commands

```sh
./test_host.sh                 # tests without hardware
idf.py build
idf.py -p PORT flash monitor   # keeps setup, Wallet keys and Nuki pairing
idf.py -p PORT erase-flash     # deletes all of them, ask first
tools/release.py build         # signed release, needs the signing key
```

`sdkconfig` is generated. After changing `sdkconfig.defaults` or `sdkconfig.local`, delete it and build again. Personal values such as `CONFIG_BRIDGE_VENDOR_NAME="Your name"` belong in `sdkconfig.local`, which git ignores.

Always flash with `idf.py flash`, not just the app. After an update the device may run from the second slot, only the complete command switches back to the first.

Only one program may use the serial port. Resetting or flashing while a monitor is attached can leave the ESP32-S3 in download mode, another reset fixes that.

## Syslog

The bridge sends a few messages (`REPORT_E/W/I` in `components/remote_log`) over UDP port 514 to *Syslog server*, by default the name `syslog.internal`. Point that name to the server in the DNS of the router. If the name does not exist, nothing is sent. This way the address can change without flashing. The server lists the bridge as `nuki-aliro-bridge`.

- UDP over Wi-Fi: messages can get lost. Up to 8 wait during an outage and arrive later with their original time.
- The text is not encrypted and tells when the door was opened. Never use `REPORT_*` for keys, setup data or APDU contents.
- The call never waits, so that it cannot delay an opening.

## Battery and standby

A cell at the BAT pads keeps the bridge running during a power failure. The XIAO cannot measure its voltage. With *Hours without power until standby* (default 0, off) the bridge goes by time: Wi-Fi gone and no USB host counts as a power failure. After that time the NFC module and the ESP32 go to sleep. Every 10 minutes the ESP32 wakes up and looks for both.

- During standby no key opens the door. The reset button starts the bridge at once, but then standby stays off until Wi-Fi or a USB host has been there again.
- A Wi-Fi failure of that length looks the same, even if the bridge still has power. Only a data cable to a running computer prevents standby then, a charger sends no signal.
- If the access points have their own backup power, the time starts when that is empty.
- It does not replace a protection circuit at the cell.

## Wi-Fi roaming

After a hard restart (power cut, crash, USB reset) an access point can throw the bridge out while it is cleaning up the old connection. The bridge then takes the next one, even if it is much weaker. ESP-IDF's roaming app corrects that: below -70 dBm it scans every 4 minutes and moves to an access point that is at least 15 dB stronger. Settings are in `sdkconfig.defaults`.

- Moving interrupts Wi-Fi for about 4 seconds. Apple Home can lose its subscription and then shows an old state until it subscribes again, about 10 minutes at most.
- The scan interval must stay below 256 seconds, ESP-IDF 6.1.1 stores it in one byte.

## Updates and releases

With *Install updates automatically* turned on, the bridge checks once a day for `nuki-aliro-bridge.ota` in the latest GitHub release. It installs it if the signature is valid and the version is higher, and restarts once no phone has been at the reader for a minute. If the new version does not reach both the network and the NFC module within three minutes, or restarts or hangs before that, the old one comes back and the broken version is not tried again.

Your own build writes the settings from menuconfig into the device. A release build keeps the stored ones, so an update changes neither the pins nor whether the latch is pulled. A setting that is new in the release gets its default from `main/Kconfig.projbuild`, `sdkconfig.local` has no effect there.

To publish a release: raise `PROJECT_VER` in `CMakeLists.txt`, run `tools/release.py build`, install the result on one device first, then run the command it prints.

To publish your own updates from a fork: run `tools/release.py keygen`, then put your public key and address into `main/Kconfig.projbuild`. The private key stays outside of the repo and needs a backup. Without it, existing devices can only be updated over USB.

## Rules that are easy to break

- **Never publish a release, turn on automatic updates or touch the signing key without being asked.** A release changes the firmware on real doors.
- **Settings that affect the door or the wiring belong in `main/settings.cpp`,** so that an update cannot change them. Its keys are stored on existing devices.
- **Never repeat a lock command that may have arrived.** The door could open twice. Only a "bad nonce" error proves that nothing happened.
- **An order to open must expire** (`OPEN_WITHIN_MS`). A late opening leaves an unattended door open.
- **Only `OperationSourceEnum::kAliro` opens the door.** Remote unlocking has to stay a deliberate choice of the owner.
- **Never log keys, nonces, setup data of a running home or APDU contents.**
- **Do not leave the NFC field on.** It disturbs Wi-Fi. `aliro_nfc.c` pulses it.
- **PN532 on UART:** `SAMConfiguration` has to follow the wake-up bytes without a gap, otherwise the module never answers after a cold start.
- **Do not change the layout of `saved_t` (Nuki) or `Record` (setup code).** They are stored in flash on existing devices.
- Matter owns the Bluetooth host and uses it during setup. The Nuki component waits until the lock belongs to a home.
- Free memory is tight, about 70 KB. The console prints it 15 seconds after the start.

Say clearly what was tested on hardware and what was only built.
