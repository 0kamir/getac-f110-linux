# getac-f110-linux

Open-source Linux support for the **Getac F110G4** rugged tablet (and likely compatible Getac tablets using the **eGalaxTouch EXC3188** `0EEF:C07A` panel and **`ACPI\MTC0303`** interface).

Tested live on **CachyOS (Arch-based)** with **Linux 7.3.9-1-cachyos (Clang/LLVM)**, **Linux 6.18.68-1-cachyos-lts (GCC)**, and **GNOME 51.2 (Wayland)**.

---

## What this solves

1. **LumiBond 2.0 Touch / Hard-Tip Pen / Glove Mode (`getac-touch`)**
   - Pure C `/dev/hidraw` CLI implementing the reverse-engineered `eGalaxTouch EXC3188-1515` (`0EEF:C07A`) vendor protocol on `COL02` (`UP=0xFF00`, Report ID `0x03`, 64-byte packets):
     - `03 04 3F 65 01 00 ...` → **Touch (Finger)**
     - `03 04 3F 65 01 01 ...` → **Pen (Hard-tip capacitive stylus)**
     - `03 04 3F 65 01 02 ...` → **Glove**
     - `03 03 36 7F 02` / `03 04 36 67 02 <0|1>` → **Query / Enable / Disable touch panel**
   - Includes proper HID report descriptor parsing (matches `COL02` reliably without hardcoded `/dev/hidrawN`).
   - Includes a udev rule (`99-getac-f110-touch.rules`) for rootless access, `getac-touch-cycle` desktop notifier helper, and a systemd unit (`getac-touch-restore.service`) that restores your saved mode on boot and after suspend/hibernate.

2. **GNOME Wayland Auto-Rotation & Tablet Mode Fix (`99-getac-f110-touch.rules`)**
   - The `0EEF:C07A` touchscreen exposes a legacy fallback mouse collection (`COL04`, `"eGalaxTouch EXC3188 ... UNKNOWN"`, `ID_INPUT_MOUSE=1`).
   - On GNOME/Mutter, that permanently attached fake mouse suppresses Tablet Mode, hides the **Auto-Rotate** toggle, and breaks automatic On-Screen Keyboard activation.
   - Our udev rule sets `ENV{LIBINPUT_IGNORE_DEVICE}="1"` strictly on the `ID_INPUT_MOUSE=1` node while keeping `ID_INPUT_TOUCHSCREEN=1` untouched.

3. **`ACPI\MTC0303` Platform Driver (`getac-f110-acpi/`, DKMS)**
   - Exposes Getac BIOS/EC controls directly via sysfs (`/sys/bus/platform/devices/MTC0303:00/`):
     - **RF power controls (`G00C` / `S00D`):** `wlan_power`, `bt_power`, `gps_power`, `nfc_power`, `wwan_power`, `rf_status`, `rf_switch`
     - **Display & power:** `sunlight_mode`, `light_sensor`, `eco_mode`, `blackout_mode`, `touchscreen_power`, `usb_powershare`, `backlight_steps`
     - **Mechanical state:** `slate_mode`, `dock_state`
   - Maps physical bezel buttons **P1–P5** (short & long press notify codes `0x80`–`0xBA`) to Linux input events (`KEY_PROG1`–`KEY_PROG4`, `KEY_LEFTMETA`, `KEY_ROTATE_DISPLAY`, `KEY_VOLUMEUP`, `KEY_VOLUMEDOWN`).
   - Auto-detects Clang/LLVM-built kernels (e.g., CachyOS) and builds cleanly on both GCC and Clang via DKMS.

---

## Hardware Status Matrix (Getac F110G4, i5-7200U)

| Subsystem | Device / ID | Status | Driver / Solution |
|---|---|---|---|
| Touchscreen + Hard-Tip Stylus + Glove | `0EEF:C07A` (`EXC3188-1515`) | **Working** | `hid-multitouch` + `getac-touch` |
| Auto-Rotation & Tablet Mode (GNOME) | `0EEF:C07A` (`COL04`) + Intel ISH | **Working** | `iio-sensor-proxy` + `99-getac-f110-touch.rules` |
| Bezel Buttons P1–P5 & BIOS/EC Controls | `ACPI\MTC0303` | **Working** | `getac_f110` DKMS module |
| Wi-Fi & Bluetooth | Intel AC 8265 (`8086:24FD`, `8087:0A2B`) | **Working** | `iwlwifi`, `btusb` (mainline) |
| Dual Hot-Swap Batteries & AC | `PNP0C0A\0`, `\1`, `ACPI0003` | **Working** | `battery`, `ac` (mainline) |
| All 9 Intel ISH Sensors | `8086:9D35`, `8087:0AC2`/`0AC3` | **Working** | `intel-ish-ipc`, `hid-sensor-hub` (mainline) |
| Dual Cameras | `05C8:0435`, `05C8:0700` | **Working** | `uvcvideo` (mainline) |
| Audio + Mic + HDMI | Realtek ALC255 (`10EC:0255`) | **Working** | `snd_hda_intel` (mainline) |
| Radio Switch | `ACPI\INT33D5` (`1071:33D5`) | **Working** | `intel-hid` (mainline) |
| Internal GPS | `COM2` (`ACPI\PNP0501\2` → `/dev/ttyS1`) | **Detected** | `8250_pnp` + `gpsd` + `gps_power` sysfs |
| NFC | EC-controlled (`nfc_power`) | **Power toggle works** | Enable via sysfs to inspect bus |

---

## Quick Install

```bash
git clone https://github.com/0kamir/getac-f110-linux.git
cd getac-f110-linux

# Generic Linux (builds getac-touch, installs udev + systemd unit, installs getac_f110 DKMS):
sudo ./install.sh

# Or full CachyOS / Arch + GNOME setup (also installs dkms, LTS headers, gpsd, binds P1 button):
sudo ./setup_gnome_f110.sh
```

> **Note:** On systems with Secure Boot enabled, enroll the DKMS MOK certificate (`/var/lib/dkms/mok.pub`) or disable Secure Boot in the Getac Insyde BIOS *(on F110G4, the `Secure Boot` menu is hidden until you set a temporary Supervisor Password under `Security`)*.

### Usage Examples

```bash
# Touch / Pen / Glove mode (no sudo needed once udev rule is installed)
getac-touch status
getac-touch mode pen      # also accepts: stylus, lapiz
getac-touch mode glove    # also accepts: guante
getac-touch mode touch    # also accepts: finger, dedo
getac-touch mode next     # cycles touch -> pen -> glove -> touch
getac-touch-cycle         # same as mode next + desktop notification (bind to P1)

# Getac MTC0303 sysfs controls
ls /sys/bus/platform/devices/MTC0303:00/
cat /sys/bus/platform/devices/MTC0303:00/rf_status
echo 1 | sudo tee /sys/bus/platform/devices/MTC0303:00/sunlight_mode
echo 1 | sudo tee /sys/bus/platform/devices/MTC0303:00/gps_power
echo 1 | sudo tee /sys/bus/platform/devices/MTC0303:00/nfc_power

# Live hardware diagnostic script
sudo ./test_live_f110.sh --interactive --gps
```

---

## Running Unit Tests

```bash
make -C getac-touch all test
```

## Documentation

- [`docs/PROTOCOLS.md`](docs/PROTOCOLS.md) — Reverse-engineered protocol specification (`EXC3188` vendor HID & `ACPI\MTC0303` methods/bitmasks)
- [`docs/HARDWARE_AUDIT.md`](docs/HARDWARE_AUDIT.md) — Full hardware subsystem audit and safe migration checklist
- [`UPSTREAM_NOTES.md`](UPSTREAM_NOTES.md) — Notes for contributing the `0EEF:C07A` `COL04` quirk to `libinput` and `MTC0303` findings to `platform-driver-x86`

---

## Nota en español

Este repositorio contiene soporte libre (GPL-2.0-or-later) para la tablet rugged **Getac F110G4** en Linux: cambio nativo entre **modo Dedo, Lápiz (punta dura LumiBond 2.0) y Guante** sin software propietario, solución al bug de **rotación automática / Modo Tablet en GNOME Wayland** causado por el mouse fantasma `COL04`, y módulo DKMS para los botones físicos **P1–P5** y controles BIOS/EC (`ACPI\MTC0303`).

## License

All code in this repository is original clean-room code licensed under **GPL-2.0-or-later**. See [`LICENSE`](LICENSE). No proprietary Windows binaries or firmware files are included.
