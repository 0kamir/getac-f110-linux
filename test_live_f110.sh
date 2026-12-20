#!/usr/bin/env bash
set -uo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
TOUCH_BIN="${SCRIPT_DIR}/getac-touch/getac-touch"
INTERACTIVE=0
CHECK_GPS=0

for arg in "$@"; do
    case "$arg" in
        --interactive|-i) INTERACTIVE=1 ;;
        --gps) CHECK_GPS=1 ;;
        -h|--help)
            echo "Usage: $(basename "$0") [--interactive] [--gps]"
            echo "Runs live hardware verification for Getac F110G4 on Linux."
            exit 0
            ;;
    esac
done

sec() {
    echo ""
    echo "================================================================"
    echo "  $1"
    echo "================================================================"
}

sec "1. System & Kernel"
uname -a
echo -n "DMI Product: "; cat /sys/class/dmi/id/product_name 2>/dev/null || echo "(unavailable)"
echo -n "DMI Vendor:  "; cat /sys/class/dmi/id/sys_vendor 2>/dev/null || echo "(unavailable)"
if command -v mokutil >/dev/null 2>&1; then
    echo -n "SecureBoot:  "; mokutil --sb-state 2>&1 || true
else
    echo "SecureBoot:  (mokutil not installed)"
fi

sec "2. Wi-Fi & Bluetooth"
ip -br a 2>/dev/null || true
if command -v lspci >/dev/null 2>&1; then
    lspci -nnk | grep -A3 -iE 'network|wireless' || true
fi
if command -v lsusb >/dev/null 2>&1; then
    echo -n "Intel BT USB: "; lsusb | grep -i '8087:0a2b' || echo "NOT FOUND"
fi

sec "3. Touchscreen & Hard-Tip Stylus (eGalaxTouch EXC3188 0EEF:C07A)"
if command -v lsusb >/dev/null 2>&1; then
    lsusb | grep -i '0eef:c07a' || echo "WARNING: 0EEF:C07A not found in lsusb"
fi
if [[ ! -x "$TOUCH_BIN" ]]; then
    if command -v getac-touch >/dev/null 2>&1; then
        TOUCH_BIN="$(command -v getac-touch)"
    elif [[ -d "${SCRIPT_DIR}/getac-touch" ]] && command -v make >/dev/null 2>&1; then
        echo "Building getac-touch..."
        make -C "${SCRIPT_DIR}/getac-touch" all || true
    fi
fi
if [[ -x "$TOUCH_BIN" ]]; then
    echo "Matched vendor hidraw node(s):"
    "$TOUCH_BIN" list || echo "(none or permission denied - try sudo)"
    echo "Current EXC3188 status:"
    "$TOUCH_BIN" status || true

    if [[ "$INTERACTIVE" -eq 1 ]]; then
        echo ""
        echo "--- Interactive Stylus/Touch Mode Test ---"
        read -rp "Press Enter to switch to PEN mode (Lapiz)..." _
        "$TOUCH_BIN" mode pen || true
        read -rp "Test the hard-tip stylus on screen now. Press Enter for GLOVE mode..." _
        "$TOUCH_BIN" mode glove || true
        read -rp "Test touch/glove now. Press Enter to restore TOUCH mode..." _
        "$TOUCH_BIN" mode touch || true
    fi
else
    echo "getac-touch binary not available."
fi

sec "4. Dual Batteries & AC"
for ps in /sys/class/power_supply/*; do
    [[ -d "$ps" ]] || continue
    name="$(basename "$ps")"
    type="$(cat "$ps/type" 2>/dev/null || echo '?')"
    cap="$(cat "$ps/capacity" 2>/dev/null || true)"
    stat="$(cat "$ps/status" 2>/dev/null || true)"
    online="$(cat "$ps/online" 2>/dev/null || true)"
    echo "  $name (type=$type): capacity=${cap:-n/a}% status=${stat:-n/a} online=${online:-n/a}"
done

sec "5. Intel ISH Sensors (Auto-Rotation & Ambient Light)"
lsmod | grep -iE 'ish|hid_sensor' || echo "(no ISH/hid_sensor modules loaded)"
for dev in /sys/bus/iio/devices/iio:device*; do
    [[ -d "$dev" ]] || continue
    echo "  $(basename "$dev"): $(cat "$dev/name" 2>/dev/null || echo '?')"
done
if command -v systemctl >/dev/null 2>&1; then
    echo -n "iio-sensor-proxy: "; systemctl is-active iio-sensor-proxy 2>&1 || true
fi

sec "6. Cameras & Audio"
ls -la /dev/video* 2>/dev/null || echo "(no /dev/video* devices)"
if command -v lsusb >/dev/null 2>&1; then
    lsusb | grep -i '05c8' || echo "(no 05c8 cameras found)"
fi
if command -v aplay >/dev/null 2>&1; then
    aplay -l 2>/dev/null | head -n 20 || true
fi
if command -v wpctl >/dev/null 2>&1; then
    wpctl status 2>/dev/null | head -n 25 || true
fi

sec "7. Internal GPS (/dev/ttyS1)"
if [[ -e /dev/ttyS1 ]]; then
    ls -la /dev/ttyS1
    if [[ "$CHECK_GPS" -eq 1 || "$EUID" -eq 0 ]]; then
        for baud in 9600 4800; do
            echo "  Listening on /dev/ttyS1 @ ${baud} baud for 3s..."
            if command -v stty >/dev/null 2>&1; then
                stty -F /dev/ttyS1 "$baud" raw -echo -echoe -echok 2>/dev/null || true
            fi
            sample="$(timeout 3 cat /dev/ttyS1 2>/dev/null | tr -cd '\11\12\15\40-\176' | head -c 400 || true)"
            if [[ -n "$sample" ]]; then
                echo "  DATA @ ${baud}:"
                echo "$sample" | head -n 8
                break
            else
                echo "  (no data @ ${baud})"
            fi
        done
    else
        echo "  (pass --gps or run with sudo to sample NMEA sentences)"
    fi
else
    echo "WARNING: /dev/ttyS1 not found"
fi

sec "8. Getac ACPI\\MTC0303 Platform Driver (getac_f110)"
ls -la /sys/bus/acpi/devices/MTC0303* 2>/dev/null || echo "WARNING: MTC0303 ACPI device not found"
MTC_DEV="/sys/bus/platform/devices/MTC0303:00"
if [[ -d "$MTC_DEV" && -r "$MTC_DEV/features" ]]; then
    for attr in features rf_status rf_switch gps_power nfc_power wwan_power wlan_power bt_power sunlight_mode light_sensor eco_mode slate_mode dock_state backlight_steps; do
        if [[ -r "$MTC_DEV/$attr" ]]; then
            printf "  %-18s: %s\n" "$attr" "$(cat "$MTC_DEV/$attr" 2>/dev/null || echo ERR)"
        fi
    done
else
    echo "  getac_f110 sysfs not active at $MTC_DEV (run sudo ./install.sh first)"
fi

echo ""
echo "Live check complete."
