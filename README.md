# open-sk61

Open-source **VIA Protocol v12** firmware and C++20 flashing helper (`sk61-tool`) for the **SKYLOONG SK61 RGB** optical keyboard (Weltrend **WT59F164**, Andes NDS32 N903-S 16-GPR core), flashed over the factory USB bootloader (**CDBoot**) with built-in multi-layer auto-recovery.

## Features

- **VIA v12 live configuration** (`usevia.app`) with [sk61_wt59f164_via.json](firmware/via/sk61_wt59f164_via.json):
  - 4 remappable layers (`MO`, `TG`, `LT`, `MT`, QMK mod-combos, remappable `Fn`)
  - 16 non-blocking macros (`M0`–`M15`, 512 B buffer, `SS_TAP`/`SS_DOWN`/`SS_UP`/`SS_DELAY`/ASCII)
  - Full Windows/QMK Consumer Control media keys (`0x00A8`–`0x00BE`: Volume, Mute, Play/Pause, Next/Prev, Stop, Rewind/FF, Brightness, Browser/App keys)
  - Configurable Tap-Hold tapping term (50–500 ms)
  - Live Key Tester matrix state
- **3× SM16159S per-key RGB engine**:
  - Effects: Off (default), Solid Color, Breathing, Rainbow Cycle, Rainbow Wave, Reactive Per-Key
  - Configurable Caps Lock indicator color (defaults to pure red, lights even when backlight is Off)
- **Persistent SPI1 flash storage**:
  - Debounced auto-save (1.5 s) of keymaps, macros, tapping term, and RGB config to external SPI NOR flash (`0xFF000`, CRC-16 protected), leaving factory storage sectors untouched
- **Multi-layer unbrickable recovery**:
  - Never modifies factory CDBoot (`[0x0000, 0x2800)`) or the final configuration page (`[0xFC00, 0x10000)`)
  - Hardware watchdog + `BMIA` SRAM mailbox armed before `main()` and on every CPU exception
  - Automatic fallback to CDBoot if USB fails to enumerate within 60 s
  - **Optical Bootmagic**: hold **Esc** while plugging in the keyboard to jump straight into CDBoot (`1EA7:0905`)
- **Native C++20 helper (`sk61-tool`)**:
  - Automatically enters CDBoot from either Open VIA or stock firmware, flashes with CRC-16 + readback verification, and reboots back into the keyboard firmware
  - Backs up the stock firmware over USB and restores it later

## Hardware Support

| Component | Target |
| --- | --- |
| MCU | Weltrend WT59F164-RG64AWT (NDS32 N903-S, 16-GPR, 64 KiB flash, 8 KiB SRAM) |
| Matrix | 61-key optical switch matrix (14 cols × 5 rows) |
| RGB Drivers | 3× SM16159S daisy-chained LED drivers |
| External Flash | SPI1 NOR flash (`U3`) |
| USB IDs | `1209:6159` (`SKYLOONG` / `SK61 Open VIA FW`) |

| Model ID | Sold as | Status |
| --- | --- | --- |
| `656801884` | SKYLOONG SK61 RGB | Tested |
| `656801878` | SK61 RGB, Asceny 60% | Tested by a user on a fork |
| `655491117` | SK61 RGB, HK Gaming GK61 | Wiring taken from its stock firmware, not tested on a keyboard yet |

The same `sk61_via.bin` works for all of them: it picks the wiring from the model ID. Run `sk61-tool list` to see yours. Some `655491117` boards have SM16136S LED drivers instead of SM16159S, and their lighting may not work correctly.

**Only optical-switch boards are supported.** Mechanical SK61/GK61 boards scan their keys differently and won't work.

## Using with VIA

1. Download `sk61_via.bin`, `sk61_wt59f164_via.json`, and `sk61-tool` for your respective platform from [Releases](../../releases) (or build from source).
2. Flash `sk61_via.bin` using `sk61-tool` (below).
3. Open [usevia.app](https://usevia.app) in a WebHID-compatible browser (Chromium-based).
4. Enable **Settings → Show Design tab**.
5. In **Design**, load `sk61_wt59f164_via.json` (**V2 definitions OFF**).
6. Authorize **SK61 Open VIA FW** and configure your keymap, macros, and lighting live.

## Flashing with `sk61-tool` (Windows, Linux, macOS)

```bash
# Back up the stock firmware (do this before the first flash, then unplug and replug the keyboard)
./sk61-tool dump stock.bin

# Flash (auto-enters CDBoot from Open VIA or Stock FW, flashes, verifies, and reboots)
./sk61-tool flash sk61_via.bin

# Go back to the stock firmware
./sk61-tool restore stock.bin

# List connected Open VIA (1209:6159), CDBoot (1EA7:0905), and Stock (1EA7:0907) devices with their model ID
./sk61-tool list

# Show keyboard info (mode and model ID, plus protocol version, firmware version, uptime and layer count on Open VIA)
./sk61-tool info

# Manually jump into CDBoot bootloader mode (can also be done by holding Esc while plugging in, resets by unplugging and replugging in)
./sk61-tool bootloader
```

On Linux, run as root (e.g. with `sudo`).

`flash` keeps the keyboard's model ID and refuses any model not listed under [Hardware Support](#hardware-support), since other SK61 variants may be wired differently. To flash one anyway at your own risk, or to restore the ID after an interrupted flash, pass the keyboard's own ID with `--model-id <id>`.

### Backing up the stock firmware

I have not been able to find a public copy of the stock firmware, so **back it up before the first flash**. Once Open VIA is installed, the original is gone. `flash` asks for confirmation before it erases stock firmware.

`dump` only reads: it switches the keyboard to the chip's built-in ISP mode (`040B:6821`), reads the whole flash twice, and saves it only if both reads match and the firmware checksum is valid. Unplug and replug the keyboard afterwards. Saved stock settings (keymaps, macros, lighting) live on a separate chip and are not included.

On Windows, ISP mode needs a driver the first time. Run `dump` once, then in **Device Manager**:

1. Right-click the new unknown USB device. In **Properties → Details → Hardware Ids** it must say `USB\VID_040B&PID_6821`.
2. Choose **Update driver → Browse my computer for drivers → Let me pick from a list**.
3. Select **Universal Serial Bus devices → WinUsb Device**, and accept the warning.
4. Run `dump` again.

Keep the file somewhere safe: it contains the manufacturer's firmware.

## Building from Source

### 1. Firmware (NDS32)

Requires the **`nds32le-elf`** cross-compiler (`nds32le-elf-gcc` + `nds32le-elf-binutils`). The WT59F164 N903-S is a 16-GPR core and must be compiled with `-march=v2 -mreduced-regs`.

```bash
# On Arch Linux (or inside archlinux:latest container)
$ make -C firmware

# Or with a custom toolchain directory
$ make -C firmware TOOLCHAIN_BIN=/path/to/nds32-toolchain/bin
```

### 2. C++ Helper App (`xmake`)

Requires [xmake](https://xmake.io) and a C++20 compiler (MSVC/GCC/Clang).

```bash
$ xmake
```

[License](LICENSE)
