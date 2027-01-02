// SPDX-License-Identifier: GPL-3.0-or-later
// Connection to the bridge. Reconnects by itself and keeps the merged panel state.
export class Link {
	#ws = null;
	state = {};
	/** "offline" (no bridge), "waiting" (bridge without emulator) or "ready" */
	status = "offline";

	constructor({ onState, onStatus }) {
		this.onState = onState;
		this.onStatus = onStatus;
		this.#open();
	}

	#setStatus(status) {
		this.status = status;
		if (status !== "ready") {
			this.state = {};
			this.onState(this.state, {});
		}
		this.onStatus(status);
	}

	#open() {
		const ws = new WebSocket(`ws://${location.host}/ws`);
		this.#ws = ws;
		ws.onmessage = ({ data }) => {
			const { t, ...rest } = JSON.parse(data);
			if (t === "status") {
				this.#setStatus(rest.connected ? "ready" : "waiting");
			} else if (t === "state") {
				Object.assign(this.state, rest);
				this.onState(this.state, rest);
			}
		};
		ws.onclose = () => {
			this.#setStatus("offline");
			setTimeout(() => this.#open(), 1000);
		};
	}

	send(m) {
		if (this.#ws.readyState === WebSocket.OPEN) {
			this.#ws.send(JSON.stringify(m));
		}
	}

	/** Press or release what hitTest() returned. */
	press(target, d) {
		this.send(target.kind === "pad" ? { t: "pad", x: target.col, y: target.row, d } : { t: "button", col: target.col, row: target.row, d });
	}

	turn(encoder, n) {
		for (; n; n -= Math.sign(n) * Math.min(16, Math.abs(n))) {
			this.send({ t: "enc", i: encoder.index, n: Math.max(-16, Math.min(16, n)) });
		}
	}
}
