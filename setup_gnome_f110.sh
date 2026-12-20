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
  1. Installs required packages (dkms, headers, LTS kernel, gpsd, iio-sensor-proxy, etc.)
  2. Runs linux/install.sh (getac-touch, getac-touch-cycle, udev, systemd, getac_f110 DKMS)
  3. Configures gpsd for internal GPS (/dev/ttyS1)
  4. Enables iio-sensor-proxy and binds physical button P1 (XF86Launch1) to getac-touch-cycle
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
            gpsd iio-sensor-proxy libnotify evtest v4l-utils flatpak
    else
        echo "  (pacman not found; install dkms, kernel headers, gpsd, iio-sensor-proxy, libnotify, evtest, v4l-utils manually)"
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

echo "==> [3/4] Configuring gpsd for internal GPS (/dev/ttyS1)..."
GPSD_CONF="/etc/default/gpsd"
if [[ "$DRY_RUN" -eq 1 ]]; then
    echo "[dry-run] write $GPSD_CONF (START_DAEMON=\"true\", USBAUTO=\"false\", DEVICES=\"/dev/ttyS1\", GPSD_OPTIONS=\"-n\")"
else
    cat > "$GPSD_CONF" <<'EOF'
# Getac F110G4 internal serial GPS (COM2 -> /dev/ttyS1)
START_DAEMON="true"
USBAUTO="false"
DEVICES="/dev/ttyS1"
GPSD_OPTIONS="-n"
EOF
fi
if command -v systemctl >/dev/null 2>&1; then
    run systemctl enable --now gpsd.socket || true
    run systemctl enable gpsd.service || true
    run systemctl enable --now iio-sensor-proxy.service || true
fi

echo "==> [4/4] Configuring GNOME shortcut (P1 / XF86Launch1 -> getac-touch-cycle)..."
configure_gnome_cmd='
set -euo pipefail
BASE="/org/gnome/settings-daemon/plugins/media-keys"
ENTRY="${BASE}/custom-keybindings/getac-touch-mode/"
CUR="$(gsettings get org.gnome.settings-daemon.plugins.media-keys custom-keybindings)"
if [[ "$CUR" == "@as []" ]]; then
    NEW="['"'"'${ENTRY}'"'"']"
elif [[ "$CUR" != *"${ENTRY}"* ]]; then
    NEW="${CUR%]}, '"'"'${ENTRY}'"'"']"
else
    NEW="$CUR"
fi
gsettings set org.gnome.settings-daemon.plugins.media-keys custom-keybindings "$NEW"
gsettings set org.gnome.settings-daemon.plugins.media-keys.custom-keybinding:${ENTRY} name "Getac Touch/Pen/Glove Mode"
gsettings set org.gnome.settings-daemon.plugins.media-keys.custom-keybinding:${ENTRY} command "/usr/local/bin/getac-touch-cycle"
gsettings set org.gnome.settings-daemon.plugins.media-keys.custom-keybinding:${ENTRY} binding "XF86Launch1"
'

if [[ "$DRY_RUN" -eq 1 ]]; then
    echo "[dry-run] gsettings bind XF86Launch1 (KEY_PROG1 / P1) -> /usr/local/bin/getac-touch-cycle"
    echo "[dry-run] Note: GNOME Wayland auto-shows on-screen keyboard on touch input (or enable via Settings -> Accessibility -> Typing -> Screen Keyboard)."
elif [[ -n "$TARGET_USER" ]]; then
    TARGET_UID="$(id -u "$TARGET_USER" 2>/dev/null || true)"
    if [[ -n "$TARGET_UID" && -S "/run/user/${TARGET_UID}/bus" ]]; then
        sudo -u "$TARGET_USER" DBUS_SESSION_BUS_ADDRESS="unix:path=/run/user/${TARGET_UID}/bus" \
            bash -c "$configure_gnome_cmd" || echo "  (warning: gsettings call failed; run as user inside GNOME session)"
    else
        echo "  No active GNOME D-Bus session found for user '$TARGET_USER'."
        echo "  Run this inside your GNOME session to bind button P1:"
        echo "    gsettings set org.gnome.settings-daemon.plugins.media-keys custom-keybindings \"['/org/gnome/settings-daemon/plugins/media-keys/custom-keybindings/getac-touch-mode/']\""
        echo "    gsettings set org.gnome.settings-daemon.plugins.media-keys.custom-keybinding:/org/gnome/settings-daemon/plugins/media-keys/custom-keybindings/getac-touch-mode/ name 'Getac Touch/Pen/Glove Mode'"
        echo "    gsettings set org.gnome.settings-daemon.plugins.media-keys.custom-keybinding:/org/gnome/settings-daemon/plugins/media-keys/custom-keybindings/getac-touch-mode/ command '/usr/local/bin/getac-touch-cycle'"
        echo "    gsettings set org.gnome.settings-daemon.plugins.media-keys.custom-keybinding:/org/gnome/settings-daemon/plugins/media-keys/custom-keybindings/getac-touch-mode/ binding 'XF86Launch1'"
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
