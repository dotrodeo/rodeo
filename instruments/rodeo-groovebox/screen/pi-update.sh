#!/usr/bin/env bash
# Update rodeo-groovebox's screen on its Pi, run from a machine that has this
# checkout and the Pi's SSH key:
#
#   instruments/rodeo-groovebox/screen/pi-update.sh --test     try this build; a reboot undoes it
#   instruments/rodeo-groovebox/screen/pi-update.sh            install it for good
#   instruments/rodeo-groovebox/screen/pi-update.sh --full     and redo the Pi's whole setup
#   instruments/rodeo-groovebox/screen/pi-update.sh --stay-rw  --full, and leave the root writable
#
# The screen is built here (pi-build.sh), not on the Pi, before anything on the
# Pi changes.
#
# The Pi's root is read-only (an overlay in RAM: a power cut can't corrupt the SD
# card, and nothing written survives a reboot), and so is /boot. So:
#
#   --test puts the new screen in that RAM and restarts it. No reboots.
#
#   Without options, it does the same, and once the new screen runs, writes that one
#   file to the card underneath the overlay, which is writable only while it does
#   (overlayroot's own overlayroot-chroot works the same way). No reboots. If the new
#   screen doesn't run, the old one comes back and the card isn't touched.
#
#   The full cycle runs instead when something besides the program changed (the
#   service, plymouth/, pi-boot-tune.sh, this script, or the picture of the boot
#   splash), the overlay is off, or with --full. It:
#
#   1. turns the overlay off and reboots, if it is on;
#   2. copies the screen, the service and plymouth/ to ~/screen, fills the
#      service template in with the Pi's user, and installs the service if it changed;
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
# Every step prints how far into the update it started, and the end lists how long
# each took. Idempotent: on a fresh Pi it does the first setup too (raspi-config
# installs overlayroot, so the Pi needs the network that once). A boot takes the
# Zero W about 100 s until SSH answers (the screen's first frame is ~32 s in).
# Never opens the Rodeo's serial port (a 'B' on it reboots the Rodeo to its
# bootloader): the screen talks to it over USB MIDI and audio only.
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
MODE=auto
STAY_RW=0
case "${1:-}" in
"") ;;
--test) MODE=test ;;
--full) MODE=full ;;
--stay-rw) MODE=full STAY_RW=1 ;;
*) echo "usage: $0 [--test | --full | --stay-rw]"; exit 2 ;;
esac

# One SSH connection for the whole run: a new one costs the Zero W seconds
CTL=$(mktemp -d /tmp/pi-update.XXXXXX)
SSH_OPTS=(-i "$PI_KEY" -o BatchMode=yes -o ConnectTimeout=10 -o ServerAliveInterval=10
    -o ControlMaster=auto -o ControlPersist=60 -o ControlPath="$CTL/ssh")
hang_up() { ssh "${SSH_OPTS[@]}" -O exit "$PI" 2>/dev/null || true; }
trap 'hang_up; rm -rf "$CTL"' EXIT
pi() { ssh "${SSH_OPTS[@]}" "$PI" "$@"; }
copy() { rsync -a -e "ssh ${SSH_OPTS[*]}" "$@"; }

STEP="" STEP_AT=0 TIMES=""
say() { # a step begins; the one before it ends
    [ -z "$STEP" ] || TIMES+=$(printf '%5d s  %s' $((SECONDS - STEP_AT)) "$STEP")$'\n'
    STEP=$* STEP_AT=$SECONDS
    printf '\n== [%d:%02d] %s\n' $((SECONDS / 60)) $((SECONDS % 60)) "$*"
}
finish() {
    say "$*"
    printf '%s%5d s  in all\n' "$TIMES" "$SECONDS"
}

overlay_on() { pi 'grep -q overlayroot=tmpfs /proc/cmdline'; }

reboot_and_wait() {
    local boot_id
    boot_id=$(pi 'cat /proc/sys/kernel/random/boot_id')
    pi 'sudo systemctl reboot' || true
    hang_up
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
    # active, and this run of the app has printed a real screen size (it got the
    # display), and five seconds on it is still the same run (it didn't crash)
    if pi 'run() { systemctl show -p InvocationID --value groovebox-screen; }
        for _ in $(seq 1 60); do
            id=$(run)
            if systemctl is-active -q groovebox-screen &&
                journalctl _SYSTEMD_INVOCATION_ID=$id --no-pager -o cat | grep -q "^screen [1-9].*layout scaled"; then
                sleep 5
                if systemctl is-active -q groovebox-screen && [ "$(run)" = "$id" ]; then
                    journalctl _SYSTEMD_INVOCATION_ID=$id --no-pager -o cat | grep -v WARNING | tail -4
                    exit 0
                fi
            fi
            sleep 3
        done
        exit 1'; then
        return 0
    fi
    echo "the screen didn't start; journalctl -u groovebox-screen on the Pi says:"
    pi 'journalctl -b -u groovebox-screen --no-pager | tail -20' || true
    return 1
}

# What the full cycle sets up besides the program, as one checksum. The full cycle
# leaves it on the Pi, so a later run can tell whether any of it changed.
setup_sum() { cat groovebox-screen.service.in pi-boot-tune.sh pi-update.sh plymouth/rodeo.* | sha256sum | cut -d' ' -f1; }

# Every library the program needs, in a version that will do
libraries_ok() {
    if pi "ldd ~/screen/$1 2>&1 | grep 'not found'"; then
        echo "the Pi lacks what is listed above"
        return 1
    fi
}

# Render the boot splash with the screen stopped, and say if it's the installed one
splash_same() {
    pi 'cd ~/screen && sudo systemctl stop groovebox-screen
        rm -f splash.png; NOAUDIO=1 SPLASH_SHOT=splash.png ./groovebox-screen >/dev/null 2>&1
        cmp -s splash.png /usr/share/plymouth/themes/rodeo/splash.png'
}

# Put the running screen's program on the card, under the overlay. The new file is
# whole on the card before it takes the old one's name.
write_to_card() {
    pi 'set -e
        card=$(findmnt -n -o OPTIONS / | tr , "\n" | sed -n "s/^lowerdir=//p")
        to=$card$HOME/screen/groovebox-screen
        [ -n "$card" ] && [ -f "$to" ]
        trap "sync; sudo mount -o remount,ro $card" EXIT
        sudo mount -o remount,rw "$card"
        sudo install -o "$(id -u)" -g "$(id -g)" -m 755 ~/screen/groovebox-screen "$to.new"
        sync
        sudo mv -f "$to.new" "$to"
        sync
        sudo mount -o remount,ro "$card"
        trap - EXIT
        cmp ~/screen/groovebox-screen "$to"
        findmnt -n -o OPTIONS "$card" | grep -q "^ro"'
}

# ---- 0. build here, for the release the Pi runs, before touching anything
say "building the screen"
SUITE=$(pi '. /etc/os-release && echo "$VERSION_CODENAME"')
PI_SUITE=$SUITE ./pi-build.sh

if [ $MODE = test ] && ! overlay_on; then
    echo "the Pi's root is writable, so a test would be permanent; run this without --test"
    exit 1
fi
if [ $MODE = auto ]; then
    if ! overlay_on; then
        echo "the overlay is off: the full cycle"
        MODE=full
    elif [ "$(pi 'cat ~/screen/setup.sum 2>/dev/null || true')" != "$(setup_sum)" ]; then
        echo "the Pi's setup changed, or was never recorded: the full cycle"
        MODE=full
    fi
fi

# ---- the quick way: no reboots
if [ $MODE != full ]; then
    say "copying it to the Pi's RAM"
    copy build/groovebox-screen "$PI:screen/groovebox-screen.new"
    libraries_ok groovebox-screen.new
    pi 'cd ~/screen && cp -p groovebox-screen groovebox-screen.old && mv groovebox-screen.new groovebox-screen'

    if [ $MODE = auto ]; then
        say "checking the boot splash"
        if ! splash_same; then
            echo "its picture changed: the full cycle"
            MODE=full
        fi
    fi
fi
if [ $MODE != full ]; then
    say "restarting the screen"
    pi 'sudo systemctl restart groovebox-screen' || true
    if ! screen_running; then
        say "putting the old screen back"
        pi 'cd ~/screen && mv groovebox-screen.old groovebox-screen && sudo systemctl restart groovebox-screen'
        exit 1
    fi
    pi 'rm -f ~/screen/groovebox-screen.old'
    if [ $MODE = test ]; then
        [ "$(pi 'cat ~/screen/setup.sum 2>/dev/null || true')" = "$(setup_sum)" ] ||
            echo "(only the program is on trial: the service, splash or boot setup may differ too)"
        finish "done: running from RAM until the Pi reboots. Run this without --test to keep it"
        exit 0
    fi
    say "writing it to the card"
    if write_to_card; then
        finish "done: the new screen is running, and on the card"
        exit 0
    fi
    echo "that didn't work: the full cycle"
fi

# ---- 1. writable
if overlay_on; then
    say "turning the overlay off"
    pi 'sudo raspi-config nonint disable_overlayfs'
    reboot_and_wait
    overlay_on && { echo "the overlay is still on"; exit 1; }
fi
pi 'sudo mount -o remount,rw /boot/firmware' # read-only in fstab; writable for this session

# ---- 2. copy
say "copying"
pi 'mkdir -p ~/screen/plymouth'
copy build/groovebox-screen groovebox-screen.service.in "$PI:screen/"
copy --delete plymouth/ "$PI:screen/plymouth/"
libraries_ok groovebox-screen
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
pi "echo $(setup_sum) >~/screen/setup.sum"

if [ $STAY_RW = 1 ]; then
    finish "done; the root stays writable (--stay-rw): run this again without it to protect the card"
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
finish "done: the root is an overlay, /boot is read-only, and the screen is running"
