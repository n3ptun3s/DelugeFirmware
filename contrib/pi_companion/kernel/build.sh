#!/usr/bin/env bash
# Builds and installs a patched snd-usb-audio module for the running kernel - see prefer-implicit-feedback.patch.
# It goes in the "updates" directory, which takes priority over the kernel's own module and leaves that untouched.
#
#   ./build.sh            build and install (run it again after every kernel update)
#   ./build.sh --remove   go back to the kernel's own module
set -euo pipefail

here=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
release=${KERNEL_RELEASE:-$(uname -r)}
kernel_dir=${KERNEL_DIR:-/lib/modules/$release/build}
module_dir=/lib/modules/$release/updates
module=$module_dir/snd-usb-audio.ko

if [[ ${1:-} == --remove ]]; then
	sudo rm -f "$module"
	sudo depmod "$release"
	echo "Removed. Reboot to go back to the kernel's own module."
	exit 0
fi

if [[ ! -d $kernel_dir ]]; then
	echo "No kernel headers in $kernel_dir. Run setup.sh first, and reboot if it updated the kernel." >&2
	exit 1
fi

# 6.12.47+rpt-rpi-v8 -> 6.12.47, and 6.12.0 -> 6.12, as the tags are named
if [[ ! $release =~ ^([0-9]+\.[0-9]+)(\.([0-9]+))? ]]; then
	echo "Can't work out the kernel version from '$release'" >&2
	exit 1
fi
version=${BASH_REMATCH[1]}
if [[ ${BASH_REMATCH[3]:-0} != 0 ]]; then
	version+=.${BASH_REMATCH[3]}
fi

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

echo "Fetching sound/usb from Linux $version..."
git clone --quiet --depth 1 --filter=blob:none --sparse --branch "v$version" -c advice.detachedHead=false \
	https://github.com/gregkh/linux "$work/linux"
git -C "$work/linux" sparse-checkout set sound/usb
patch -d "$work/linux" -p1 <"$here/prefer-implicit-feedback.patch"

echo "Building..."
make -C "$kernel_dir" M="$work/linux/sound/usb" -j"$(nproc)" snd-usb-audio.ko

if [[ ${1:-} == --build-only ]]; then
	cp "$work/linux/sound/usb/snd-usb-audio.ko" .
	echo "Built $PWD/snd-usb-audio.ko, not installed."
	exit 0
fi

sudo install -D -m 644 "$work/linux/sound/usb/snd-usb-audio.ko" "$module"
sudo depmod "$release"
echo "Installed. Reboot, then check with: ./measure.sh info"
