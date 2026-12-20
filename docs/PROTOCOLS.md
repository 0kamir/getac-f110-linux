# Getac F110G4 — Reverse-Engineered Protocols

Reverse-engineered directly from the live Getac F110G4 (`i5-7200U`, BIOS `R1.19.070520`, Windows 10 Pro build `19045`) and its installed driver/utility stack (`EetiHg64.dll`, `GueGeM.dll`, `GManager.exe`, `GuDrvi.dll`, `GtcKmdfBs.sys`, `mtcBSv64.pdb`, `HidEvtFlt.sys`, `GmProfileSettings.xml`, and raw `DSDT`).

---

## 1. Built-in Touch & Hard-Tip Stylus (Lápiz): eGalaxTouch EXC3188-1515

- **USB ID:** `0EEF:C07A` (Rev `0x1501`)
- **Product String:** `eGalaxTouch EXC3188-1515-09.00.00` (`Sirius_1515`, type `PCAP3188UR Series`, firmware `01E`)
- **Hardware note:** `MTC0303` reports `HasTouchScreen() = True`, `HasDigitizer() = False`, `IsDualModePanel() = False`. There is **no built-in Wacom EMR/active digitizer**. The tablet uses Getac's **LumiBond 2.0** capacitive panel where the hard-tip stylus (*lápiz*) is enabled by switching the EXC3188 controller into **Pen mode** (`mode=1`).
- *(Historical non-present device `USB\VID_28BD&PID_0930` in Windows PnP was a previously attached external XP-Pen tablet, supported on Linux via `digimend` / `OpenTabletDriver` if ever plugged in.)*

### HID Collections

| Collection | Usage Page / Usage | Report ID | Report Sizes (Bytes) | Purpose |
|---|---|---|---|---|
| `COL01` | `0x000D` / `0x0004` | `0x06` | In: 56, Feat: 257 | Multitouch touchscreen (5 contacts/report, max 12, logical `0..4095`, physical `256.1 × 144.0 mm`). Features: `0x0E` (`0x53`/`0x55`), `0x07` (`UP=0xFF00 U=0x00C5`, 256B). |
| **`COL02`** | **`0xFF00` / `0x0001`** | **`0x03`** | **In: 64, Out: 64** | **Vendor command channel** (used by `EetiHg64.dll` / `getac-touch`). |
| `COL03` | `0x000D` / `0x000E` | `0x05` | Feat: 3 | Microsoft Input Configuration (`0x52`/`0x53`). |
| `COL04` | `0x0001` / `0x0001` | `0x01` | In: 6 | Fallback HID mouse (`0..4095`). Ignored via `LIBINPUT_IGNORE_DEVICE=1` in `99-getac-f110-touch.rules` so GNOME/Mutter enables Tablet Mode and Auto-Rotation. |

### Vendor Command Protocol (`COL02`, Report ID `0x03`, 64 bytes zero-padded)

All packets sent and received on `COL02` are 64 bytes, starting with Report ID `0x03`, length byte, command bytes, and parameters, zero-padded to 64 bytes.

| Function (`EetiHg64.dll`) | Output Packet (hex) | Parameters | Expected Response |
|---|---|---|---|
| `FingerGloveMode` (Query) | `03 04 3F 65 00 00 ...` | `op=0x00` (get) | `03 04 3F 65 00 <mode> ...` |
| `FingerGloveMode` (Set) | `03 04 3F 65 01 <mode> ...` | `op=0x01`, `mode`: **`0`=Touch/Dedo**, **`1`=Pen/Lápiz**, **`2`=Glove/Guante** | `03 04 3F 65 <op> <mode> ...` |
| `EnhanceWaterproofMode` (Query) | `03 04 3F 6C 00 00 ...` | `op=0x00` (get) | `03 04 3F 6C 00 <state> ...` |
| `EnhanceWaterproofMode` (Set) | `03 04 3F 6C 01 <state> ...` | `op=0x01`, `0`=off, `1`=on | `03 04 3F 6C <op> <state> ...` |
| `PCAPGetTouchState` | `03 03 36 7F 02 00 ...` | `func=0x02` (`TOUCH_STATE_TOUCH_MODE`) | `03 04 36 7F 02 <enabled> ...` |
| `PCAPSetTouchState` | `03 04 36 67 02 <en> ...` | `func=0x02`, `0`=disable, `1`=enable | `03 04 36 67 ...` (ACK) |
| `EX5960SetWorkingMode` *(legacy)* | `03 04 3F 48 <lo> <hi> ...` | 16-bit LE mode (older EX5960 controllers) | Echo bytes `[4..5]` |

From `GManager.exe` IL (`TouchScreenSensor` + `EetiTs.FingerGloveMode`):
- `get_TouchMode` -> `mode == 0`
- `get_PenMode` -> `mode == 1`
- `get_GloveMode` -> `mode == 2`

`GManager.exe` sends `mode` via `EetiTs.set_FingerGloveMode(mode)` and persists it for restore on resume.

### Live Hardware Verification (`live Windows hardware probe`)

Tested read-only against the real `\\?\hid#vid_0eef&pid_c07a&col02#<instance-id>` interface on Windows:

```text
[Query 1] FingerGloveMode (Touch/Pen/Glove) [0x3F 0x65 op=0]:
  TX (64B): 03 04 3F 65 00 00 00 ...
  RX (64B): 03 04 3F 65 00 00 00 ...
  PARSED: mode=0 (0=Touch, 1=Pen, 2=Glove)

[Query 2] EnhanceWaterproofMode (Rain) [0x3F 0x6C op=0]:
  TX (64B): 03 04 3F 6C 00 00 00 ...
  RX: TIMEOUT

[Query 3] PCAPGetTouchState (func=0x02) [0x36 0x7F 0x02]:
  TX (64B): 03 03 36 7F 02 00 00 ...
  RX (64B): 03 04 36 7F 02 01 00 ...
  PARSED: touch_enabled=1
```

> **Note:** On this `EXC3188-1515` (`Sirius_1515`, fw `01E`) unit, `FingerGloveMode` (`0x3F 0x65`) and `PCAPGetTouchState` (`0x36 0x7F`) respond immediately with exact expected layouts. `EnhanceWaterproofMode` (`0x3F 0x6C`) times out on this firmware — `GManager.exe` itself does not call it, only `FingerGloveMode`. The `rain` subcommand remains available in `getac-touch` for firmware variants that implement `0x3F 0x6C`.

---

## 2. Getac Platform Interface (`ACPI\MTC0303`)

On Windows, `GtcKmdfBs.sys` (`\Device\MTC0303`) acts as an encrypted (`BCryptDecrypt` CBC using registry keys `SD1`–`SD3`) bridge over ACPI method evaluation on `ACPI\MTC0303`. On Linux, our kernel module `getac_f110.ko` evaluates the ACPI methods directly.

### ACPI Methods (from `GuDrvi.dll` `eMETHOD` enum & raw `DSDT`)

| Method | Code (ASCII) | Purpose | Access |
|---|---|---|---|
| `G000` | `GET_FEATURE` | Supported feature bitmask | RO |
| `G005` | `GET_BACKLIGHT_STEPS` | LCD backlight steps (live: `21`) | RO |
| `G006` / `S007` | `GET_SUNLIGHT` / `SET_SUNLIGHT` | Sunlight-readable boost mode | RW |
| `G008` / `S009` | `GET_L_SENSOR` / `SET_L_SENSOR` | Ambient light sensor auto-brightness | RW |
| `G00A` / `S00B` | `GET_ECO` / `SET_ECO` | ECO mode | RW |
| `G00C` / `S00D` | `GET_RF_STATE` / `SET_RF_STATE` | Wireless device presence & power | RW |
| `G00E` | `GET_DOCK` | Dock state (`0`=undocked) | RO |
| `G012` | `GET_ROTATE_STATE` | Slate/Tablet orientation state | RO |
| `G018` / `S019` | `GET_DIMMER` / `SET_DIMMER` | Dimmer / Blackout / Night Vision | RW |
| `G01A` / `S024` | `GET_TOUCHSCREEN` / `SET_TOUCHSCREEN` | Touchscreen hardware power | RW |
| `G01C` | `GET_RF_SWITCH` | Hardware RF kill switch state | RO |
| `G042` / `S043` | `GET_USBCHARG_SETTING` / `SET_USBCHARG_SETTING` | USB PowerShare / charging | RW |
| `MFFF` | `SET_APP_CONNECT` | Notify BIOS/EC OS utility connected (`1`/`0`) | WO |

### RF Status Bitmasks (`G00C` / `S00D`)

Live `G00C` value on this tablet: `494` (`0x01EE`) = WLAN, BT, GPS connected & ON; NFC connected & OFF; WWAN not connected.

| Radio | Connected bit (`G00C`) | ON bit (`G00C`) | Target bit (`S00D`) |
|---|---|---|---|
| WWAN | `0x0001` | `0x0010` | `0x0001` |
| WLAN | `0x0002` | `0x0020` | `0x0002` |
| Bluetooth | `0x0004` | `0x0040` | `0x0004` |
| GPS | `0x0008` | `0x0080` | `0x0008` |
| NFC | `0x0100` | `0x1000` | `0x0100` |

Exact `S00D` write transformation (from `GuDrvi.dll` IL):
```c
u32 target = (current_g00c & 0xF0F0U) >> 4;
if (enable) target |= set_mask;
else        target &= ~set_mask;
acpi_eval("S00D", target);
```

### Dimmer / Blackout Bitmask (`G018` / `S019`)

Live `G018` value on this tablet: `256` (`0x0100`).
- Low byte (`val & 0x00FF`): active flag (`0`=off, non-zero=on).
- High byte (`val & 0xFF00`): `0x0100` = Blackout mode, `0x0200` = Night Vision mode.

### Physical Bezel Buttons (from `GmProfileSettings.xml`)

| Button | Label | Short Notify | Long Notify | Linux Key Mapping (`getac_f110.ko`) |
|---|---|---|---|---|
| P1 | Extra | `0x80` | `0xB0` | `KEY_PROG1` / `KEY_PROG2` |
| P2 | P1 | `0x8C` | `0xBC` | `KEY_PROG3` / `KEY_PROG4` |
| P3 | WinKey | `0x82` | `0xB2` | `KEY_LEFTMETA` / `KEY_ROTATE_DISPLAY` |
| P4 | UP | `0x84` | `0xB4` | `KEY_VOLUMEUP` |
| P5 | DOWN | `0x8A` | `0xBA` | `KEY_VOLUMEDOWN` |

---

## 3. Wireless Radio Event Filter (`ACPI\INT33D5`)

On Windows, `HidEvtFlt.sys` exposes `VID=0x1071 PID=0x33D5` with a single HID input button report (`ReportID=0x01`, `UP=0x0001`, `U=0x00C6` — Wireless Radio Controls). On Linux, this is handled natively by the mainline `intel-hid` kernel driver.
