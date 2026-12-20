# Getac F110G4 — Linux Hardware Audit & Migration Checklist

Target unit: **Getac F110G4** (`<hostname>`), Intel Core **i5-7200U**, 8 GB RAM, BIOS `INSYDE Corp. R1.19.070520` (2019-10-14).

## Subsystem Matrix

| Subsystem | Hardware / ID (Windows) | Linux Driver / Stack | Status | Action Needed |
|---|---|---|---|---|
| CPU / Chipset | Intel i5-7200U, Kaby Lake / Sunrise Point LP (`8086:5904`, `9D4E`, `9D21`, `9D23`, `9D31`) | Mainline kernel | Native | None |
| GPU | Intel HD Graphics 620 (`8086:5916`, subsys `1071:E203`) | `i915` | Native | None |
| Storage | Micron 1100 SATA SSD (`8086:9D03`) | `ahci` | Native | Verify TRIM (`fstrim.timer`) |
| Wi-Fi | Intel Dual Band Wireless-AC 8265 (`8086:24FD`) | `iwlwifi` | Native | Ensure `linux-firmware` installed |
| Bluetooth | Intel Wireless Bluetooth (`8087:0A2B`) | `btusb` | Native | Ensure `linux-firmware` installed |
| Audio | Realtek ALC255 (`10EC:0255`, subsys `1071:E203`) + Intel HDMI (`8086:280B`) | `snd_hda_intel` | Native | Test speakers, internal mic & 3.5mm jack on Live USB |
| Cameras | Sunplus/Realtek USB cameras (`05C8:0435` Full HD, `05C8:0700` `FN80AF-443H`) | `uvcvideo` | Native | Test front/rear cameras in Cheese/OBS |
| Dual Batteries | `ACPI\PNP0C0A\0`, `ACPI\PNP0C0A\1` + `ACPI\ACPI0003` | `battery`, `ac` | Native | Verify both hot-swap batteries report correctly |
| Sensors (Auto-rotate / ALS) | Intel ISH (`8086:9D35`, `8087:0AC2`/`0AC3`) | `intel-ish-ipc`, `hid-sensor-hub`, `iio-sensor-proxy` | Native | Verify rotation orientation on Live USB (add udev `ACCEL_MOUNT_MATRIX` if inverted) |
| **Internal GPS** | `ACPI\PNP0501\2` (`COM2`, `0x2E8`, IRQ 3; `IsGpsConnected=True`) | `8250_pnp` (`/dev/ttyS1`) + `gpsd` | Native + Custom power | Verify NMEA output on `/dev/ttyS1` (for QField!); toggle via `getac_f110` `gps_power` |
| **NFC** | Connected (`IsNfcConnected=True`, powered OFF in EC) | Depends on bus once enabled | Custom power | Enable via `echo 1 > .../nfc_power` on Live USB and inspect `lsusb`/`i2cdetect` |
| Radio / Dock / Slate Switches | `ACPI\INT33D5` (`1071:33D5`), `ACPI\MSFT9001`, `ACPI\MSFT9002` | `intel-hid`, `intel-vbtn` / `soc_button_array` | Native | Confirm airplane/dock/slate events with `libinput debug-events` |
| **Touchscreen + Hard-Tip Stylus (Lápiz) + Glove** | eGalaxTouch `EXC3188-1515` (`0EEF:C07A`, LumiBond 2.0) | `hid-multitouch` + **`getac-touch`** | **Custom CLI** | Install `getac-touch` + udev rule + `getac-touch-restore.service` |
| **Getac BIOS/EC Controls & P1–P5 Buttons** | `ACPI\MTC0303` (`GtcKmdfBs.sys`) | **`getac_f110.ko`** (DKMS) | **Custom kmod** | Install `getac-f110-acpi` via `./install.sh` |
| External Graphics Tablet *(optional, not built-in)* | `USB\VID_28BD&PID_0930` (XP-Pen, previously plugged in) | `digimend` / `OpenTabletDriver` | External | Install only if you connect that external tablet |
| Optional/Dock Drivers Found in Driver Store | `egisfp.inf` (fingerprint), `akccid.inf` (smartcard), `dl*.inf` (DisplayLink), `netax88179` | Not present in live PnP | N/A | Only relevant if attached via dock/expansion |

---

## Safe Migration Checklist (Do Not Wipe Windows Yet!)

1. **Create a Linux Live USB** (e.g., CachyOS / Fedora / Ubuntu with kernel >= 6.6) and copy `./` onto it (or pull over SSH/network).
2. **Boot the F110G4 from Live USB** (disable Secure Boot in Insyde BIOS if unsigned DKMS module fails to load, or enroll a MOK key).
3. **Run basic hardware checks:**
   - Wi-Fi & BT: `ip a`, `bluetoothctl list`
   - Touch: confirm `hid-multitouch` detects `0EEF:C07A` and multi-touch works (`libinput debug-events`).
   - Audio & cameras: test speaker, mic, jack, `v4l2-ctl --list-devices`.
   - Dual batteries: `upower -e` / `ls /sys/class/power_supply/`.
   - Auto-rotation & ALS: `monitor-sensor`.
   - GPS: `cat /dev/ttyS1` (or `stty -F /dev/ttyS1 9600 raw && head -n 10 /dev/ttyS1` — try 9600/4800/38400/115200 baud) and verify `gpsd` + QField.
4. **Install our custom Getac stack:**
   ```bash
      sudo ./install.sh
   ```
5. **Test our custom tools live:**
   - Touch / Pen / Glove:
     ```bash
     getac-touch list
     getac-touch status
     getac-touch mode pen    # test hard-tip stylus!
     getac-touch mode glove  # test with glove!
     getac-touch mode touch  # back to finger mode
     ```
   - Platform controls & P1–P5 buttons:
     ```bash
     ls /sys/bus/platform/devices/MTC0303:00/
     cat /sys/bus/platform/devices/MTC0303:00/rf_status
     cat /sys/bus/platform/devices/MTC0303:00/sunlight_mode
     sudo evtest   # press P1-P5 short & long; check dmesg for any unhandled notify codes
     ```
   - Bind P1 (e.g. `KEY_PROG1`) in your desktop environment (KDE/GNOME) to `getac-touch mode next` for one-button Touch/Pen/Glove switching!
   - Test suspend/resume and confirm `getac-touch-restore.service` restores your selected mode.
6. **Optional NFC check:**
   ```bash
   echo 1 | sudo tee /sys/bus/platform/devices/MTC0303:00/nfc_power
   lsusb; dmesg | tail -n 30
   ```
7. **Once everything passes**, consider backing up the Windows EFI/recovery (or imaging the Micron SSD) before performing the full Linux installation and re-running `sudo ./install.sh`.
