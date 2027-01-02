// SPDX-License-Identifier: GPL-3.0-or-later
// Backend for a running delugemu: feeds its "dz-event" input and reads the panel state back.
import { QmpClient } from "./qmp.js";

// The firmware drops detents that come as a burst. All of them arrive from 5 ms apart on (measured with 1.2.1).
const DETENT_MS = 10;
const MAX_PENDING = 24;
const TYPES = ["deluge-input", "deluge-oled", "deluge-padgrid", "deluge-skin"];

export class Delugemu {
	#qmp = null;
	#dev = null;
	#stopped = false;
	#pending = new Array(6).fill(0);
	#turning = new Array(6).fill(false);
	onConnection = () => {};

	constructor(socketPath, log = console.log) {
		this.path = socketPath;
		this.log = log;
	}

	get connected() {
		return this.#dev !== null;
	}

	/** Keep connecting until stopped, so the emulator may start or restart at any time. */
	async start() {
		let lastError = "";
		while (!this.#stopped) {
			try {
				let lost;
				const gone = new Promise((r) => (lost = r));
				this.#qmp = await QmpClient.connect(this.path, lost);
				this.#dev = await this.#qmp.findDevices(TYPES);
				lastError = "";
				this.log("Emulator verbunden");
				this.onConnection(true);
				await gone;
				this.#dev = null;
				this.#pending.fill(0);
				this.log("Emulator getrennt");
				this.onConnection(false);
			} catch (e) {
				this.#qmp?.close();
				this.#qmp = null;
				if (e.message !== lastError) {
					lastError = e.message;
					this.log(`Warte auf den Emulator (${this.path}): ${e.message}`);
				}
			}
			await new Promise((r) => setTimeout(r, 1000));
		}
	}

	stop() {
		this.#stopped = true;
		this.#qmp?.close();
	}

	send(m) {
		if (!this.connected) {
			return;
		}
		if (m.t === "enc") {
			this.#pending[m.i] = Math.max(-MAX_PENDING, Math.min(MAX_PENDING, this.#pending[m.i] + m.n));
			this.#turn(m.i);
		} else {
			const dir = m.d ? "down" : "up";
			this.#event(m.t === "pad" ? `pad ${m.x} ${m.y} ${dir}` : `button ${m.col} ${m.row} ${dir}`);
		}
	}

	#event(text) {
		this.#qmp.set(this.#dev["deluge-input"], "dz-event", text).catch((e) => this.log(`${text}: ${e.message}`));
	}

	async #turn(i) {
		if (this.#turning[i]) {
			return;
		}
		this.#turning[i] = true;
		while (this.connected && this.#pending[i]) {
			const step = Math.sign(this.#pending[i]);
			this.#pending[i] -= step;
			this.#event(`encoder ${i} ${step}`);
			await new Promise((r) => setTimeout(r, DETENT_MS));
		}
		this.#turning[i] = false;
	}

	async read() {
		const { "deluge-oled": oled, "deluge-padgrid": pads, "deluge-skin": skin } = this.#dev;
		const q = this.#qmp;
		const [fb, page, rgb, leds, gold, seg] = await Promise.all([
			q.get(oled, "dz-framebuffer"),
			q.get(oled, "dz-page-start"),
			q.get(pads, "dz-pad-leds"),
			q.get(skin, "dz-leds"),
			q.get(skin, "dz-gold-knob"),
			q.get(skin, "dz-seven-seg"),
		]);
		return { oled: fb, page, pads: rgb, leds, gold, seg };
	}
}
