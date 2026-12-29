#!/usr/bin/env bash
# Prepares a Raspberry Pi (Raspberry Pi OS Lite, 64-bit) to run JACK on the Deluge's multitrack USB audio.
#
#   ./setup.sh             make the changes (asks for sudo where it needs it)
#   ./setup.sh --dry-run   only show them
#   ./setup.sh --remove    take the config files away again (packages stay)
set -euo pipefail

limits_conf=/etc/security/limits.d/95-deluge-pi.conf
modprobe_conf=/etc/modprobe.d/deluge-usb-audio.conf
governor_unit=/etc/systemd/system/deluge-pi-governor.service
user=${SUDO_USER:-$(id -un)}
dry_run=false

run() {
	if $dry_run; then
		printf 'would run:'
		printf ' %q' "$@"
		printf '\n'
	else
		"$@"
	fi
}

# The new contents of the file are on stdin
write_file() {
	if $dry_run; then
		echo "would write $1:"
		sed 's/^/    /'
	else
		sudo tee "$1" >/dev/null
		echo "wrote $1"
	fi
}

case ${1:-} in
"") ;;
--dry-run) dry_run=true ;;
--remove)
	sudo systemctl disable --now "$(basename "$governor_unit")" 2>/dev/null || true
	sudo rm -f "$limits_conf" "$modprobe_conf" "$governor_unit"
	sudo systemctl daemon-reload
	echo "Removed the config files. Reboot to finish. For the kernel module: kernel/build.sh --remove"
	exit 0
	;;
*)
	sed -n '2,6s/^# \{0,1\}//p' "$0" >&2
	exit 2
	;;
esac

if [[ $(uname -m) != aarch64 ]]; then
	echo "Warning: this is meant for a 64-bit Raspberry Pi OS, not $(uname -m)" >&2
fi

echo "== Packages"
# Don't stop to ask whether JACK may use realtime priority: the limits below allow it
if ! $dry_run; then
	echo "jackd2 jackd/tweak_rt_limits boolean false" | sudo debconf-set-selections
fi
run sudo apt-get update
packages=(jackd2 python3-jack-client alsa-utils git build-essential)
# jack_iodelay moved into a package of its own in newer releases
if apt-cache show jack-example-tools >/dev/null 2>&1; then
	packages+=(jack-example-tools)
fi
kernel_flavour=$(uname -r | grep -oE 'rpi-(v8-rt|v8|2712)$' || true)
if [[ -n $kernel_flavour ]]; then
	packages+=("linux-headers-$kernel_flavour")
else
	echo "Not a Raspberry Pi OS kernel ($(uname -r)): install its headers yourself for kernel/build.sh" >&2
fi
run sudo apt-get install -y "${packages[@]}"

echo "== Realtime priority for the audio group"
write_file "$limits_conf" <<'EOF'
@audio - rtprio 95
@audio - memlock unlimited
EOF
run sudo usermod -aG audio "$user"

echo "== Deluge USB audio"
# implicit_fb only gets used with the patched module from kernel/build.sh
write_file "$modprobe_conf" <<'EOF'
options snd-usb-audio vid=0x16d0 pid=0x0ce2 implicit_fb=1
EOF

echo "== CPU at full speed"
write_file "$governor_unit" <<'EOF'
[Unit]
Description=Keep the CPU at full speed for audio

[Service]
Type=oneshot
ExecStart=/bin/sh -c 'for g in /sys/devices/system/cpu/cpufreq/policy*/scaling_governor; do echo performance > "$g"; done'

[Install]
WantedBy=multi-user.target
EOF
run sudo systemctl daemon-reload
run sudo systemctl enable "$(basename "$governor_unit")"

echo
if $dry_run; then
	echo "Dry run: nothing was changed."
else
	echo "Done. Reboot, then run kernel/build.sh, and reboot again."
fi
