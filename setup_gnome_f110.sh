#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
DRY_RUN=0
SKIP_PACKAGES=0
TARGET_USER="${SUDO_USER:-}"

usage() {
    cat <<EOF
Usage: $(basename "$0") [--dry-run] [--skip-packages] [--user <username>]

Post-install configuration for Getac F110G4 running CachyOS + GNOME:
  1. Installs required packages (dkms, headers, LTS kernel, gpsd, GTK4/libadwaita, GStreamer, ffmpeg, exiftool)
  2. Runs install.sh (getac-touch, getac_f110 DKMS, F110 Control, F110 Camera, udev rules)
  3. Configures gpsd with USB auto-detection (handles external USB GNSS receivers cleanly)
  4. Enables iio-sensor-proxy, binds physical bezel buttons (XF86Launch1-4), and disables Ctrl+Alt+Del logout collision
EOF
}

while [[ $# -gt 0 ]]; do
    case "$1" in
        --dry-run) DRY_RUN=1; shift ;;
        --skip-packages) SKIP_PACKAGES=1; shift ;;
        --user)
            if [[ $# -lt 2 ]]; then echo "error: --user needs a username" >&2; exit 2; fi
            TARGET_USER="$2"; shift 2 ;;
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

if [[ "$SKIP_PACKAGES" -eq 0 ]]; then
    echo "==> [1/4] Installing CachyOS/Arch packages..."
    if command -v pacman >/dev/null 2>&1; then
        run pacman -S --needed --noconfirm \
            dkms linux-cachyos-headers linux-cachyos-lts linux-cachyos-lts-headers \
            gpsd iio-sensor-proxy libnotify evtest v4l-utils flatpak \
            python-gobject gtk4 libadwaita python-cairo \
            gstreamer gst-plugins-good gst-plugins-bad gst-plugin-gtk \
            ffmpeg perl-image-exiftool
    else
        echo "  (pacman not found; install dkms, kernel headers, gpsd, iio-sensor-proxy, libnotify, evtest, v4l-utils, python-gobject, gtk4, libadwaita, python-cairo, gstreamer plugins, ffmpeg, and exiftool manually)"
    fi
else
    echo "==> [1/4] Skipping package installation (--skip-packages)."
fi

echo "==> [2/4] Installing Getac F110G4 drivers and CLI tools..."
if [[ "$DRY_RUN" -eq 1 ]]; then
    run "${SCRIPT_DIR}/install.sh" --dry-run
else
    "${SCRIPT_DIR}/install.sh"
fi

echo "==> [3/4] Configuring gpsd (USB auto-detect; internal COM2 note)..."
GPSD_CONF="/etc/default/gpsd"
if [[ "$DRY_RUN" -eq 1 ]]; then
    echo "[dry-run] write $GPSD_CONF (START_DAEMON=\"true\", USBAUTO=\"true\", DEVICES=\"\", GPSD_OPTIONS=\"-n\")"
else
    cat > "$GPSD_CONF" <<'EOF'
# Getac F110G4 GPS configuration
# Units with the optional internal GPS (ACPI\GET1301) use COM2 (/dev/ttyS3, 0x2E8).
# USBAUTO="true" automatically supports external USB GNSS receivers (e.g., u-blox 8).
START_DAEMON="true"
USBAUTO="true"
DEVICES=""
GPSD_OPTIONS="-n"
EOF
fi
if command -v systemctl >/dev/null 2>&1; then
    run systemctl enable --now gpsd.socket || true
    run systemctl enable gpsd.service || true
    run systemctl enable --now iio-sensor-proxy.service || true
fi

echo "==> [4/4] Configuring GNOME bezel button shortcuts (XF86Launch1-4)..."
configure_gnome_cmd='
set -euo pipefail
BASE="/org/gnome/settings-daemon/plugins/media-keys/custom-keybindings"

# Reset briefly to avoid transient duplicate-accelerator errors in gsd-media-keys
gsettings set org.gnome.settings-daemon.plugins.media-keys custom-keybindings "[]"
# F110G4 EC emits hardware Ctrl+Alt+Del alongside P1 long-press; prevent unintended logout popup
gsettings set org.gnome.settings-daemon.plugins.media-keys logout "[]"

gsettings set org.gnome.settings-daemon.plugins.media-keys.custom-keybinding:${BASE}/getac-sunlight-mode/ name "Getac: Sunlight Mode"
gsettings set org.gnome.settings-daemon.plugins.media-keys.custom-keybinding:${BASE}/getac-sunlight-mode/ command "/usr/local/bin/getac-sunlight-toggle"
gsettings set org.gnome.settings-daemon.plugins.media-keys.custom-keybinding:${BASE}/getac-sunlight-mode/ binding "XF86Launch1"

gsettings set org.gnome.settings-daemon.plugins.media-keys.custom-keybinding:${BASE}/getac-touch-mode/ name "Getac: Touch/Pen/Glove Mode"
gsettings set org.gnome.settings-daemon.plugins.media-keys.custom-keybinding:${BASE}/getac-touch-mode/ command "/usr/local/bin/getac-touch-cycle"
gsettings set org.gnome.settings-daemon.plugins.media-keys.custom-keybinding:${BASE}/getac-touch-mode/ binding "XF86Launch2"

gsettings set org.gnome.settings-daemon.plugins.media-keys.custom-keybinding:${BASE}/getac-f110-camera/ name "Getac: F110 Camera (GPS)"
gsettings set org.gnome.settings-daemon.plugins.media-keys.custom-keybinding:${BASE}/getac-f110-camera/ command "/usr/local/bin/f110-camera --trigger"
gsettings set org.gnome.settings-daemon.plugins.media-keys.custom-keybinding:${BASE}/getac-f110-camera/ binding "XF86Launch3"

gsettings set org.gnome.settings-daemon.plugins.media-keys.custom-keybinding:${BASE}/getac-f110-control/ name "Getac: F110 Control"
gsettings set org.gnome.settings-daemon.plugins.media-keys.custom-keybinding:${BASE}/getac-f110-control/ command "/usr/local/bin/f110-control"
gsettings set org.gnome.settings-daemon.plugins.media-keys.custom-keybinding:${BASE}/getac-f110-control/ binding "XF86Launch4"

sleep 0.5
gsettings set org.gnome.settings-daemon.plugins.media-keys custom-keybindings "['"'"'${BASE}/getac-sunlight-mode/'"'"', '"'"'${BASE}/getac-touch-mode/'"'"', '"'"'${BASE}/getac-f110-camera/'"'"', '"'"'${BASE}/getac-f110-control/'"'"']"
'

if [[ "$DRY_RUN" -eq 1 ]]; then
    echo "[dry-run] gsettings set logout [] and bind XF86Launch1-4 -> sunlight, touch-cycle, f110-camera --trigger, f110-control"
    echo "[dry-run] Note: GNOME Wayland auto-shows on-screen keyboard on touch input (or enable via Settings -> Accessibility -> Typing -> Screen Keyboard)."
elif [[ -n "$TARGET_USER" ]]; then
    TARGET_UID="$(id -u "$TARGET_USER" 2>/dev/null || true)"
    if [[ -n "$TARGET_UID" && -S "/run/user/${TARGET_UID}/bus" ]]; then
        sudo -u "$TARGET_USER" DBUS_SESSION_BUS_ADDRESS="unix:path=/run/user/${TARGET_UID}/bus" \
            bash -c "$configure_gnome_cmd" || echo "  (warning: gsettings call failed; run as user inside GNOME session)"
    else
        echo "  No active GNOME D-Bus session found for user '$TARGET_USER'."
        echo "  Run inside your GNOME session to bind XF86Launch1-4 (sunlight, touch-cycle, f110-camera, f110-control)."
    fi
fi

echo ""
echo "Setup complete!"
echo "Optional field apps:"
echo "  flatpak install flathub ch.opengis.qfield"
echo "  sudo pacman -S --needed okular"
echo "Note: GNOME Wayland enables touch gestures and auto-rotation via iio-sensor-proxy."
echo "      You can force the on-screen keyboard anytime with:"
echo "        gsettings set org.gnome.desktop.a11y.applications screen-keyboard-enabled true"
