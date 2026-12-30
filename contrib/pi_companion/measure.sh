#!/usr/bin/env bash
# Measures how well the Deluge's multitrack USB audio works on this machine. See README.md for how to set the Deluge up.
#
#   ./measure.sh info                 is the Deluge there, and set up right?
#   ./measure.sh latency [options]    round trip Pi -> Deluge -> Pi, in ms
#   ./measure.sh soak [options]       count xruns, while passing USB 5/6 back to the Deluge
#
#   -p FRAMES    JACK period (default 128)
#   -n PERIODS   JACK periods (default 3)
#   -t SECONDS   how long to measure (default: latency 10, soak 1800)
set -euo pipefail

usb_id=16d0:0ce2
rate=44100
period=128
periods=3
seconds=

die() {
	echo "$*" >&2
	exit 1
}

usage() {
	sed -n '2,10s/^# \{0,1\}//p' "$0" >&2
	exit 2
}

[[ $# -gt 0 ]] || usage
mode=$1
shift
while getopts p:n:t: option; do
	case $option in
	p) period=$OPTARG ;;
	n) periods=$OPTARG ;;
	t) seconds=$OPTARG ;;
	*) usage ;;
	esac
done
for number in "$period" "$periods" "${seconds:-1}"; do
	[[ $number =~ ^[1-9][0-9]*$ ]] || usage
done

find_card() {
	local usbid
	for usbid in /proc/asound/card*/usbid; do
		if [[ -r $usbid && $(<"$usbid") == "$usb_id" ]]; then
			card=$(dirname "$usbid")
			return
		fi
	done
	die "No Deluge with USB audio found. Is it connected, on firmware c1.4, and not in OFF mode?"
}

# The Playback or Capture part of the card's stream description
stream_info() {
	awk -v part="$1:" '/^(Playback|Capture):/ { on = ($1 == part) } on' "$card/stream0"
}

check_multitrack() {
	if ! stream_info Capture | grep 'Channels: 8' >/dev/null; then
		die "The Deluge isn't in multitrack mode: set SETTINGS > USB AUDIO > MODE to MULTITRACK, and restart it."
	fi
}

# Which of the playback stream's two alternate settings is in use: 1 follows the Deluge's clock, 2 the Pi's
report_clock() {
	local altset
	altset=$(stream_info Playback | sed -n 's/^ *Altset = \([0-9]*\).*/\1/p')
	case $altset in
	1) echo "Clock: following the Deluge (good)" ;;
	2) echo "Clock: NOT following the Deluge, so expect regular xruns. Run kernel/build.sh and reboot." ;;
	*) echo "Clock: unknown (the playback stream isn't running)" ;;
	esac
}

jack_pid=
log=
cleanup() {
	if [[ -n $jack_pid ]]; then
		kill "$jack_pid" 2>/dev/null || true
		wait "$jack_pid" 2>/dev/null || true
	fi
	[[ -z $log ]] || rm -f "$log"
}
trap cleanup EXIT

start_jack() {
	log=$(mktemp)
	export JACK_NO_AUDIO_RESERVATION=1 JACK_NO_START_SERVER=1
	if jack_lsp >/dev/null 2>&1; then
		die "JACK is already running. Stop it first."
	fi

	local driver
	if [[ -n ${FAKE_DELUGE:-} ]]; then # To try this script without one
		driver=(-d dummy -r "$rate" -p "$period" -C 8 -P 4)
	else
		driver=(-d alsa -d "hw:${card##*/card}" -r "$rate" -p "$period" -n "$periods" -i 8 -o 4)
	fi
	jackd -R -P 80 "${driver[@]}" >"$log" 2>&1 &
	jack_pid=$!

	for _ in {1..50}; do
		if jack_lsp 2>/dev/null | grep '^system:playback_4$' >/dev/null; then
			echo "JACK: $rate Hz, $period frames x $periods"
			return
		fi
		if ! kill -0 "$jack_pid" 2>/dev/null; then
			break
		fi
		sleep 0.2
	done
	cat "$log" >&2
	die "JACK didn't start. If the device is busy, stop PipeWire or whatever else has it open."
}

report_throttling() {
	if command -v vcgencmd >/dev/null; then
		local throttled
		throttled=$(vcgencmd get_throttled) || return 0
		if [[ $throttled == throttled=0x0 ]]; then
			echo "Power and temperature: fine"
		else
			echo "Power and temperature: PROBLEM since the last boot ($throttled) - check the power supply and cooling"
		fi
	fi
}

prepare() {
	if [[ -z ${FAKE_DELUGE:-} ]]; then
		find_card
		check_multitrack
	fi
	start_jack
	if [[ -z ${FAKE_DELUGE:-} ]]; then
		report_clock
	fi
}

info() {
	find_card
	echo "Found: $(<"${card}/id") ($card)"
	check_multitrack
	echo "Multitrack: on"
	if stream_info Playback | grep 'Implicit Feedback Mode: Yes' >/dev/null; then
		echo "Implicit feedback: set up"
	else
		echo "Implicit feedback: NOT set up. Run setup.sh and reboot."
	fi
	if [[ $(modinfo -n snd-usb-audio) == */updates/* ]]; then
		echo "Kernel module: patched"
	else
		echo "Kernel module: the kernel's own, which won't follow the Deluge's clock. Run kernel/build.sh and reboot."
	fi
}

latency() {
	echo "This plays a test tone to the Deluge. Turn it down first if it isn't set up for this yet."
	prepare

	local results
	results=$(mktemp)
	stdbuf -oL jack_iodelay >"$results" 2>&1 &
	local pid=$!
	for _ in {1..25}; do
		jack_lsp | grep '^jack_delay:in$' >/dev/null && break
		sleep 0.2
	done
	jack_connect jack_delay:out system:playback_1
	jack_connect jack_delay:out system:playback_2
	jack_connect "${FAKE_LOOPBACK:-system:capture_3}" jack_delay:in
	sleep "${seconds:-10}"
	kill "$pid" 2>/dev/null || true
	wait "$pid" 2>/dev/null || true

	# jack_iodelay marks unreliable measurements with ??, and an inverted signal with Inv
	local summary
	summary=$(awk '/total roundtrip latency/ && !/\?\?/ { print $3 }' "$results" | sort -n | awk '
		{ ms[NR] = $1 }
		END { if (NR) printf "median %.1f ms (%.1f to %.1f, %d measurements)", ms[int((NR + 1) / 2)], ms[1], ms[NR], NR }')
	rm -f "$results"
	[[ -n $summary ]] || die "No signal came back. Check the audio clip's settings against the README."
	echo "Round trip: $summary"
}

soak() {
	prepare
	# 5/6 rather than 3/4, which the clip for measuring the latency goes to: that would make a feedback loop
	jack_connect system:capture_5 system:playback_1
	jack_connect system:capture_6 system:playback_2

	local result=0
	"$(dirname "$0")/monitor.py" "${seconds:-1800}" || result=$?
	report_throttling
	return "$result"
}

case $mode in
info | latency | soak) "$mode" ;;
*) usage ;;
esac
