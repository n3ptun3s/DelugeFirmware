#!/usr/bin/env python3
"""Watches a running JACK server for a while, and reports its xruns and DSP load.

Exits with 0 if there were no xruns, 1 if there were, and 2 if the server went away.
"""

import argparse
import sys
import threading
import time

import jack


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("seconds", type=int)
    parser.add_argument(
        "--every", type=int, default=60, help="seconds between progress lines"
    )
    args = parser.parse_args()

    xruns = []
    stopped = threading.Event()
    client = jack.Client("deluge-monitor", no_start_server=True)
    start = time.monotonic()

    @client.set_xrun_callback
    def xrun(_delay_us):
        xruns.append(time.monotonic() - start)

    @client.set_shutdown_callback
    def shutdown(_status, _reason):
        stopped.set()

    loads = []
    next_report = args.every
    with client:
        while (elapsed := time.monotonic() - start) < args.seconds:
            if stopped.wait(min(1, args.seconds - elapsed)):
                break
            loads.append(client.cpu_load())
            if elapsed >= next_report:
                print(
                    f"  {elapsed / 60:5.1f} min: {len(xruns)} xruns, DSP load max {max(loads):.0f}%",
                    flush=True,
                )
                next_report += args.every

    elapsed = time.monotonic() - start
    if stopped.is_set():
        print(f"JACK stopped after {elapsed:.0f} s", file=sys.stderr)
        return 2
    print(f"Xruns: {len(xruns)} in {elapsed / 60:.1f} min")
    if xruns:
        print(
            "  at (s): "
            + ", ".join(f"{t:.0f}" for t in xruns[:20])
            + (" ..." if len(xruns) > 20 else "")
        )
    if loads:
        print(
            f"DSP load: average {sum(loads) / len(loads):.0f}%, max {max(loads):.0f}%"
        )
    return 1 if xruns else 0


if __name__ == "__main__":
    sys.exit(main())
