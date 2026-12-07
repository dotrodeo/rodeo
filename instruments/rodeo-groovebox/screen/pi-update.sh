#!/usr/bin/env bash
# Update rodeo-groovebox's screen on its Pi, run from a machine that has this
# checkout and the Pi's SSH key:
#
#   instruments/rodeo-groovebox/screen/pi-update.sh            the whole cycle
#   instruments/rodeo-groovebox/screen/pi-update.sh --stay-rw  and leave the root writable
#
# The Pi's root is read-only (an overlay in RAM: a power cut can't corrupt the SD
# card, and nothing written survives a reboot), and so is /boot. So an update:
#
#   1. turns the overlay off and reboots, if it is on;
#   2. copies src/, the Makefile, the service and plymouth/ to ~/screen, builds
#      the screen there, fills the service template in with the Pi's user, and
#      installs the service if it changed;
#   3. renders the boot splash (the app's own splash, SPLASH_SHOT) and, if it or
#      the theme changed, installs it as Plymouth's theme (rebuilding the
#      initramfs: a few minutes on a Zero W); keeps the boot quiet (no rainbow, no
#      logo, no cursor) and the timers a read-only root has no use for off; and
#      runs pi-boot-tune.sh (Wi-Fi as a NetworkManager profile, cloud-init off,
#      unneeded services masked: it says why);
#   4. restarts the screen and checks it runs;
#   5. turns the overlay and a read-only /boot back on, reboots, and checks the
#      root is an overlay and the screen came back by itself.
#
# Idempotent: on a fresh Pi it does the first setup too (raspi-config installs
# overlayroot, so the Pi needs the network that once). A boot takes the Zero W
# about 100 s until SSH answers (the screen's first frame is ~32 s in). Never opens the Rodeo's serial port (a 'B' on it reboots
# the Rodeo to its bootloader): the screen talks to it over USB MIDI and audio only.
#
# Which Pi: GROOVEBOX_PI (user@host) and GROOVEBOX_PI_KEY, from the environment
# or from local.env at the repo root (gitignored; copy local.env.example). PI and
# PI_KEY still override both. Defaults: rodeo@rodeo-groovebox.local and
# ~/.ssh/groovebox_pi.
set -euo pipefail

cd "$(dirname "$0")"
ROOT=$(git rev-parse --show-toplevel 2>/dev/null || echo ../../..)
# shellcheck source=/dev/null
[ -f "$ROOT/local.env" ] && . "$ROOT/local.env"
PI=${PI:-${GROOVEBOX_PI:-rodeo@rodeo-groovebox.local}}
PI_KEY=${PI_KEY:-${GROOVEBOX_PI_KEY:-$HOME/.ssh/groovebox_pi}}
STAY_RW=0
[ "${1:-}" = "--stay-rw" ] && STAY_RW=1

SSH_OPTS=(-i "$PI_KEY" -o BatchMode=yes -o ConnectTimeout=10 -o ServerAliveInterval=10)
pi() { ssh "${SSH_OPTS[@]}" "$PI" "$@"; }
say() { printf '\n== %s\n' "$*"; }

overlay_on() { pi 'grep -q overlayroot=tmpfs /proc/cmdline'; }

reboot_and_wait() {
    local boot_id
    boot_id=$(pi 'cat /proc/sys/kernel/random/boot_id')
    pi 'sudo systemctl reboot' || true
    printf 'waiting for the Pi to come back'
    for _ in $(seq 1 120); do # ten minutes
        sleep 5
        printf '.'
        local now
        now=$(pi 'cat /proc/sys/kernel/random/boot_id' 2>/dev/null) || continue
        if [ -n "$now" ] && [ "$now" != "$boot_id" ]; then
            echo " up"
            return 0
        fi
    done
    echo " gave up after ten minutes"
    return 1
}

screen_running() {
    # active, and the app has printed its screen size this boot (it got the display)
    for _ in $(seq 1 60); do
        if pi 'systemctl is-active -q groovebox-screen && journalctl -b -u groovebox-screen --no-pager | grep -q "layout scaled"'; then
            pi 'journalctl -b -u groovebox-screen --no-pager -o cat | grep -v WARNING | tail -4'
            return 0
        fi
        sleep 5
    done
    echo "the screen didn't start; journalctl -u groovebox-screen on the Pi says:"
    pi 'journalctl -b -u groovebox-screen --no-pager | tail -20' || true
    return 1
}

# ---- 1. writable
if overlay_on; then
    say "turning the overlay off"
    pi 'sudo raspi-config nonint disable_overlayfs'
    reboot_and_wait
    overlay_on && { echo "the overlay is still on"; exit 1; }
fi
pi 'sudo mount -o remount,rw /boot/firmware' # read-only in fstab; writable for this session

# ---- 2. build
say "copying and building"
rsync -a --delete -e "ssh ${SSH_OPTS[*]}" src/ "$PI:screen/src/"
rsync -a -e "ssh ${SSH_OPTS[*]}" Makefile groovebox-screen.service.in "$PI:screen/"
rsync -a --delete -e "ssh ${SSH_OPTS[*]}" plymouth/ "$PI:screen/plymouth/"
pi 'cd ~/screen && { make >make.log 2>&1 || { tail -30 make.log; exit 1; }; }'
pi 'cd ~/screen && sed "s|@USER@|$(id -un)|g; s|@HOME@|$HOME|g" groovebox-screen.service.in >groovebox-screen.service'
if ! pi 'cmp -s ~/screen/groovebox-screen.service /etc/systemd/system/groovebox-screen.service'; then
    say "installing the service"
    pi 'sudo cp ~/screen/groovebox-screen.service /etc/systemd/system/ && sudo systemctl daemon-reload && sudo systemctl enable groovebox-screen'
fi

# ---- 3. the boot splash, and a quiet boot
say "the boot splash"
pi 'sudo systemctl stop groovebox-screen
    # (raylib writes a screenshot to the working directory, whatever the path)
    cd ~/screen && rm -f splash.png && NOAUDIO=1 SPLASH_SHOT=splash.png ./groovebox-screen >/dev/null 2>&1
    mv splash.png plymouth/splash.png || { echo "the splash did not render"; exit 1; }
    T=/usr/share/plymouth/themes/rodeo
    changed=0
    for f in rodeo.plymouth rodeo.script splash.png; do
        cmp -s plymouth/$f $T/$f || changed=1
    done
    grep -q "^Theme=rodeo" /etc/plymouth/plymouthd.conf || changed=1
    if [ $changed = 1 ]; then
        sudo mkdir -p $T && sudo cp plymouth/rodeo.plymouth plymouth/rodeo.script plymouth/splash.png $T/
        echo "installing the theme and rebuilding the initramfs (a few minutes)"
        sudo plymouth-set-default-theme -R rodeo
    else
        echo "unchanged"
    fi
    C=/boot/firmware/cmdline.txt
    for opt in logo.nologo vt.global_cursor_default=0 loglevel=3; do
        grep -qw "$opt" $C || sudo sed -i "s/\$/ $opt/" $C
    done
    grep -q "^disable_splash=1" /boot/firmware/config.txt || echo "disable_splash=1" | sudo tee -a /boot/firmware/config.txt >/dev/null
    # with the root in RAM, the package lists and man index would only fill it
    sudo systemctl disable --now apt-daily.timer apt-daily-upgrade.timer man-db.timer 2>/dev/null || true'

# ---- 3b. a faster boot: Wi-Fi as a NetworkManager profile, no cloud-init, fewer services
say "a faster boot"
pi 'sudo bash -s' <pi-boot-tune.sh

# ---- 4. run it
say "restarting the screen"
pi 'sudo systemctl restart groovebox-screen'
screen_running

if [ $STAY_RW = 1 ]; then
    say "done; the root stays writable (--stay-rw): run this again without it to protect the card"
    exit 0
fi

# ---- 5. read-only again
say "turning the overlay and a read-only /boot on"
# raspi-config would install overlayroot itself, but carries on if that fails
pi 'dpkg -s overlayroot >/dev/null 2>&1 || { sudo apt-get update -q && sudo apt-get install -y -q overlayroot; }'
pi 'sudo raspi-config nonint enable_overlayfs && sudo raspi-config nonint enable_bootro'
reboot_and_wait
root_fs=$(pi 'findmnt -n -o FSTYPE /')
boot_opts=$(pi 'findmnt -n -o OPTIONS /boot/firmware')
echo "/ is $root_fs; /boot/firmware is $boot_opts"
[ "$root_fs" = overlay ] || { echo "the root is not an overlay"; exit 1; }
[[ $boot_opts == ro,* ]] || { echo "/boot is writable"; exit 1; }
screen_running
say "done: the root is an overlay, /boot is read-only, and the screen is running"
