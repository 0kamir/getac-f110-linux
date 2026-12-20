# Upstream Contribution Notes

This file summarizes the two hardware findings from the Getac F110G4 that are good candidates for upstream Linux projects.

---

## 1. `libinput` / `systemd` quirk — `0EEF:C07A` (`COL04` fallback mouse)

- **Device:** `eGalax Inc. eGalaxTouch EXC3188-1515-09.00.00` (`USB 0EEF:C07A`, rev `0x1501`)
- **Issue:** In addition to the HID multitouch touchscreen (`COL01`, `UP=0x000D U=0x0004`, Report ID `0x06`, `ID_INPUT_TOUCHSCREEN=1`), the controller exposes a legacy fallback mouse collection (`COL04`, `UP=0x0001 U=0x0001`, Report ID `0x01`) which Linux enumerates as:
  - Name: `"eGalax Inc. eGalaxTouch EXC3188-1515-09.00.00 UNKNOWN"`
  - Properties: `ID_INPUT=1`, `ID_INPUT_MOUSE=1`
- **Impact:** On GNOME/Mutter (Wayland), this permanently attached virtual mouse causes Mutter to assume an external pointer device is always present, suppressing Tablet Mode, hiding the **Auto-Rotate** quick-settings toggle, and disabling automatic On-Screen Keyboard activation.
- **Confirmed Fix:** Ignoring only the `ID_INPUT_MOUSE=1` node restores full Tablet Mode and Auto-Rotation immediately:
  ```udev
  ACTION=="add|change", SUBSYSTEM=="input", ENV{ID_VENDOR_ID}=="0eef", ENV{ID_MODEL_ID}=="c07a", ENV{ID_INPUT_MOUSE}=="1", ENV{LIBINPUT_IGNORE_DEVICE}="1"
  ```
- **Where to submit:** `https://gitlab.freedesktop.org/libinput/libinput` (device quirk / udev ignore) or Linux `drivers/hid/hid-quirks.c` (`HID_QUIRK_MULTI_INPUT` / ignoring `COL04`).

---

## 2. `platform-driver-x86` (`ACPI\MTC0303` / `getac-mpmd`)

Additional F110G4 observations confirmed on live hardware (`DMI: GETAC F110G4`, BIOS `R1.19.070520`):

- **ACPI methods verified returning integer values:**
  - `G005` (`backlight_steps`): `21`
  - `G006`/`S007` (`sunlight_mode`): `0`
  - `G008`/`S009` (`light_sensor`): `1`
  - `G00A`/`S00B` (`eco_mode`): `0`
  - `G00C`/`S00D` (`rf_status`/`set`): `0x01ee` (bit layout documented in `docs/PROTOCOLS.md`; write transform is `target = (status & 0xF0F0) >> 4` with radio bit toggled)
  - `G00E` (`dock_state`): `0`
  - `G012` (`slate_mode`): `256`
  - `G018`/`S019` (`dimmer`/`blackout`): `0x0100` (low byte = active flag, `0x0100` = blackout, `0x0200` = night vision)
  - `G01A`/`S024` (`touchscreen_power`): `1`
  - `G01C` (`rf_switch`): `1`
  - `G042`/`S043` (`usb_powershare`): `0`
  - `MFFF(1)` / `MFFF(0)`: OS utility connect/disconnect notification
- **Note on `G000`:** Returns `-EIO` under `acpi_evaluate_integer()` on F110G4 (returns a buffer/package rather than integer).
- **Physical bezel button notify codes (P1–P5 short/long):**
  - P1: `0x80` / `0xB0`
  - P2: `0x8C` / `0xBC`
  - P3 (WinKey): `0x82` / `0xB2`
  - P4 (Vol+): `0x84` / `0xB4`
  - P5 (Vol-): `0x8A` / `0xBA`
