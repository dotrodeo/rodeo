#!/usr/bin/env bash
# A faster boot for rodeo-groovebox's Pi (a Zero W: one core, so everything that
# runs at boot is in the screen's way). Run on the Pi as root with the overlay off;
# pi-update.sh does that (it pipes this to `sudo bash -s`). Idempotent.
#
# Measured 2026-12-05, before: the screen's first frame ~98 s after the kernel
# started, Wi-Fi and SSH at ~270 s. Where the time went:
#   - NetworkManager, fed Wi-Fi by netplan (cloud-init's network-config), rewrote
#     /etc/netplan/90-NM-*.yaml on every boot, and each write ran `netplan
#     generate` and a systemd daemon-reload: 4 reloads, ~31 s each.
#   - cloud-init (Python) sat in front of sysinit.target, so in front of the
#     screen: ~34 s.
#   - Services an appliance has no use for, all sharing the one core.
#
# So:
#   1. Wi-Fi becomes a plain NetworkManager profile, built from the netplan one
#      already on the Pi (the password stays on the Pi, never in this repo).
#   2. netplan stops feeding NetworkManager: its yaml goes to /root/netplan-backup
#      and cloud-init's network config is off.
#   3. cloud-init is off (/etc/cloud/cloud-init.disabled). What it set up (the
#      hostname, the user, the timezone, ssh, avahi) is already on the root.
#   4. The unneeded services are masked.
# After (2026-12-06, two boots with the overlay on): the screen started at ~49 s
# and drew at ~64 s (its first try loses the race for the display and restarts);
# Wi-Fi at ~108 s, SSH at ~114 s. NetworkManager still runs `netplan generate`
# and one daemon-reload (~30 s) every time it starts, even with no netplan yaml
# and even when generate fails: that's built into this NetworkManager, so only
# replacing it (e.g. systemd-networkd + wpa_supplicant) would remove it.
#
# Undo: unmask the units, rm /etc/cloud/cloud-init.disabled and
# /etc/cloud/cloud.cfg.d/99-groovebox-no-network.cfg, and restore
# /root/netplan-backup/*.yaml to /etc/netplan.
set -euo pipefail

[ "$(id -u)" = 0 ] || { echo "run as root"; exit 1; }
if grep -q overlayroot=tmpfs /proc/cmdline; then
    echo "the overlay is on: nothing written here would last"; exit 1
fi

NMDIR=/etc/NetworkManager/system-connections
WIFI=$NMDIR/groovebox-wifi.nmconnection

# ---- 1. Wi-Fi as a NetworkManager profile
if [ -f "$WIFI" ]; then
    echo "wifi: $WIFI already there"
else
    # the profile netplan generated for wlan0 (in /run while netplan still feeds NM)
    src=$(ls /run/NetworkManager/system-connections/netplan-wlan0-*.nmconnection 2>/dev/null | head -1 || true)
    [ -n "$src" ] || { echo "wifi: no netplan wlan0 profile to build from, and no $WIFI; stopping"; exit 1; }
    ssid=$(awk -F= '/^\[/{s=$0} s=="[wifi]" && $1=="ssid"{sub(/^ssid=/,""); print; exit}' "$src")
    psk=$(awk -F= '/^\[/{s=$0} s=="[wifi-security]" && $1=="psk"{sub(/^psk=/,""); print; exit}' "$src")
    keymgmt=$(awk -F= '/^\[/{s=$0} s=="[wifi-security]" && $1=="key-mgmt"{print $2; exit}' "$src")
    [ -n "$ssid" ] && [ -n "$psk" ] || { echo "wifi: couldn't read the SSID and key from $src; stopping"; exit 1; }
    umask 077
    cat >"$WIFI.tmp" <<EOF
[connection]
id=groovebox-wifi
uuid=$(cat /proc/sys/kernel/random/uuid)
type=wifi
interface-name=wlan0
autoconnect=true

[wifi]
mode=infrastructure
ssid=$ssid

[wifi-security]
key-mgmt=${keymgmt:-wpa-psk}
psk=$psk

[ipv4]
method=auto

[ipv6]
method=ignore
EOF
    chown root:root "$WIFI.tmp"
    chmod 600 "$WIFI.tmp"
    mv "$WIFI.tmp" "$WIFI"
    echo "wifi: wrote $WIFI (from $src)"
fi
nmcli connection load "$WIFI"
nmcli -g NAME,AUTOCONNECT,FILENAME connection show | grep -F "$WIFI" \
    || { echo "wifi: NetworkManager didn't take $WIFI; stopping"; exit 1; }

# ---- 2. netplan stops feeding NetworkManager
install -d -m 700 /root/netplan-backup
for f in /etc/netplan/*.yaml; do
    [ -e "$f" ] || continue
    cp -p "$f" /root/netplan-backup/
    rm -f "$f"
    echo "netplan: moved $f to /root/netplan-backup"
done
cat >/etc/cloud/cloud.cfg.d/99-groovebox-no-network.cfg <<'EOF'
# rodeo-groovebox: Wi-Fi is a NetworkManager profile (pi-boot-tune.sh), not netplan
network: {config: disabled}
EOF

# ---- 3. cloud-init off
touch /etc/cloud/cloud-init.disabled
echo "cloud-init: disabled"

# ---- 4. services an appliance has no use for
UNITS=(
    bluetooth.service
    cups.service cups.socket cups.path cups-browsed.service
    rpcbind.service rpcbind.socket nfs-client.target nfs-blkmap.service rpc-statd-notify.service
    rpi-eeprom-update.service
    glamor-test.service rp1-test.service
    e2scrub_reap.service e2scrub_all.timer
    sshswitch.service
    keyboard-setup.service console-setup.service
    rpi-usb-gadget-ics.service
    udisks2.service accounts-daemon.service
    fstrim.timer dpkg-db-backup.timer logrotate.timer
)
present=()
for u in "${UNITS[@]}"; do
    systemctl cat "$u" >/dev/null 2>&1 && present+=("$u")
done
systemctl disable "${present[@]}" >/dev/null 2>&1 || true
systemctl mask "${present[@]}" >/dev/null 2>&1
echo "masked: ${present[*]}"

# ---- 5. the screen first (2026-12-06: its first frame was still ~62 s in; with
# this and groovebox-screen.service's early start, ~32 s, two boots with the
# overlay on: the app starts at 23.4 s, the Rodeo's audio at ~32 s, Wi-Fi at
# ~91 s, SSH at ~97 s, and the one reload is 15 s, not 33)
# The swap generator spent ~13 s of every boot, and ~15 s of every daemon-reload,
# working out a swap that the overlay then fails to set up anyway.
install -d /etc/systemd/system-generators
ln -sfn /dev/null /etc/systemd/system-generators/rpi-swap-generator
# The Rodeo's USB MIDI and audio driver, loaded early rather than when udev's
# coldplug gets to it (~58 s), so the screen finds the Rodeo sooner.
echo snd-usb-audio >/etc/modules-load.d/groovebox.conf
# Plymouth is already up from the initramfs; plymouth-start would only start it
# again, after udev, over the screen (which now starts before udev is done).
systemctl mask plymouth-start.service >/dev/null 2>&1
# The network and SSH wait for the screen's first frame (it's Type=notify, and
# gives up waiting after its TimeoutStartSec), then come up as before.
for u in NetworkManager.service avahi-daemon.service ssh.service; do
    install -d "/etc/systemd/system/$u.d"
    printf '[Unit]\n# rodeo-groovebox: after the screen'"'"'s first frame (pi-boot-tune.sh)\nAfter=groovebox-screen.service\n' \
        >"/etc/systemd/system/$u.d/10-after-groovebox-screen.conf"
done
# No fsck of /boot (vfat, read-only at run time): 2.6 s
awk 'BEGIN{OFS="\t"} $2=="/boot/firmware" && NF>=6 && $6!="0" {$6="0"; changed=1} {print}' /etc/fstab >/etc/fstab.new
if cmp -s /etc/fstab /etc/fstab.new; then rm /etc/fstab.new; else mv /etc/fstab.new /etc/fstab && echo "fstab: no fsck of /boot"; fi
# No camera to look for, and no Bluetooth (its service is masked; the kernel still
# loaded its firmware). /boot is writable here: pi-update.sh remounts it.
C=/boot/firmware/config.txt
if [ -w $C ]; then
    sed -i 's/^camera_auto_detect=1$/camera_auto_detect=0/' $C
    grep -q '^dtoverlay=disable-bt$' $C || printf '\n[all]\ndtoverlay=disable-bt\n' >>$C
else
    echo "config.txt: /boot is read-only; skipped"
fi
systemctl daemon-reload

# ---- what still sets the box up without cloud-init
echo "hostname: $(cat /etc/hostname); user: $(getent passwd "${SUDO_USER:-root}" | cut -d: -f1,7);" \
    "timezone: $(readlink /etc/localtime);" \
    "ssh: $(systemctl is-enabled ssh); avahi: $(systemctl is-enabled avahi-daemon)"
