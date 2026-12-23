#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
TOUCH_DIR="${SCRIPT_DIR}/getac-touch"
ACPI_DIR="${SCRIPT_DIR}/getac-f110-acpi"
CONTROL_DIR="${SCRIPT_DIR}/getac-f110-control"
DRY_RUN=0
NO_DKMS=0

usage() {
    cat <<EOF
Usage: $(basename "$0") [--dry-run] [--no-dkms]

Installs the Getac F110G4 Linux support stack:
  - getac-touch CLI   -> /usr/local/bin/getac-touch
  - udev rules        -> /etc/udev/rules.d/99-getac-f110-{touch,acpi}.rules
  - systemd service   -> /etc/systemd/system/getac-touch-restore.service
  - getac_f110 kmod   -> DKMS (or direct make + modprobe fallback)
  - F110 Control/Cam  -> /usr/local/bin/{f110-control,f110-camera,getac-sunlight-toggle}
EOF
}

while [[ $# -gt 0 ]]; do
    case "$1" in
        --dry-run) DRY_RUN=1; shift ;;
        --no-dkms) NO_DKMS=1; shift ;;
        -h|--help) usage; exit 0 ;;
        *) echo "Unknown option: $1" >&2; usage; exit 2 ;;
    esac
done

run() {
    if [[ "$DRY_RUN" -eq 1 ]]; then
        printf '[dry-run]'
        printf ' %q' "$@"
        printf '\n'
    else
        "$@"
    fi
}

if [[ "$DRY_RUN" -eq 0 && "$EUID" -ne 0 ]]; then
    echo "error: run with sudo (or pass --dry-run to preview commands)." >&2
    exit 1
fi

echo "==> [1/4] Building and installing getac-touch..."
run make -C "$TOUCH_DIR" all test
run make -C "$TOUCH_DIR" install

echo "==> [2/4] Reloading udev rules and enabling getac-touch-restore.service..."
run udevadm control --reload-rules
run udevadm trigger --subsystem-match=hidraw
if command -v systemctl >/dev/null 2>&1; then
    run systemctl daemon-reload
    run systemctl enable getac-touch-restore.service
else
    echo "  (systemctl not found; skipping service enable)"
fi

echo "==> [3/4] Installing getac_f110 ACPI platform driver..."
if [[ "$NO_DKMS" -eq 1 ]]; then
    echo "  (--no-dkms specified; building module directly)"
    run make -C "$ACPI_DIR" all
    run modprobe -r getac_f110 || true
    run insmod "${ACPI_DIR}/getac_f110.ko"
elif command -v dkms >/dev/null 2>&1; then
    PKG_NAME="getac-f110"
    PKG_VER="1.0.0"
    DKMS_SRC="/usr/src/${PKG_NAME}-${PKG_VER}"
    run rm -rf "$DKMS_SRC"
    run mkdir -p "$DKMS_SRC"
    run cp -a "${ACPI_DIR}/getac_f110.c" "${ACPI_DIR}/Makefile" "${ACPI_DIR}/dkms.conf" "$DKMS_SRC/"
    run dkms remove -m "$PKG_NAME" -v "$PKG_VER" --all || true
    run dkms add -m "$PKG_NAME" -v "$PKG_VER"
    run dkms build -m "$PKG_NAME" -v "$PKG_VER"
    run dkms install -m "$PKG_NAME" -v "$PKG_VER" --force
    run modprobe getac_f110
else
    echo "  (dkms not found; falling back to direct make && insmod)"
    run make -C "$ACPI_DIR" all
    run modprobe -r getac_f110 || true
    run insmod "${ACPI_DIR}/getac_f110.ko"
fi

echo "==> [4/4] Installing F110 Control, F110 Camera, and ACPI udev rule..."
run install -m 644 "${CONTROL_DIR}/99-getac-f110-acpi.rules" /etc/udev/rules.d/99-getac-f110-acpi.rules
run install -m 755 "${CONTROL_DIR}/f110-control" "${CONTROL_DIR}/f110-camera" "${CONTROL_DIR}/getac-sunlight-toggle" /usr/local/bin/
run mkdir -p /usr/local/share/applications /usr/local/share/icons/hicolor/scalable/apps
run install -m 644 "${CONTROL_DIR}/f110-control.desktop" "${CONTROL_DIR}/f110-camera.desktop" /usr/local/share/applications/
run install -m 644 "${CONTROL_DIR}/f110-control.svg" "${CONTROL_DIR}/f110-camera.svg" /usr/local/share/icons/hicolor/scalable/apps/
run udevadm control --reload-rules
run udevadm trigger --subsystem-match=platform --sysname-match=MTC0303:00
if command -v gtk-update-icon-cache >/dev/null 2>&1; then
    run gtk-update-icon-cache -q -t -f /usr/local/share/icons/hicolor || true
fi

echo "Done! Try: getac-touch status | f110-control | f110-camera"
