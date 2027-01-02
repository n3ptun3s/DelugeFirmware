// SPDX-License-Identifier: GPL-3.0-or-later
// Stand-in for the emulator, to try the page without firmware: pads toggle their colour, buttons their LED,
// and encoders move a bar on the display.
import { ledIndex, padOffset } from "../shared/protocol.js";

export class Mock {
	connected = true;
	onConnection = () => {};
	events = [];
	#pads = Buffer.alloc(18 * 8 * 3);
	#leds = new Array(36).fill("0");
	#bars = [64, 64, 64, 64, 64, 64];

	async start() {
		this.onConnection(true);
	}

	stop() {}

	send(m) {
		this.events.push(m);
		if (m.t === "pad" && m.d) {
			const o = padOffset(m.x, m.y);
			const lit = this.#pads[o] || this.#pads[o + 1] || this.#pads[o + 2];
			const hue = (m.x * 14 + m.y * 32) % 256;
			this.#pads.set(lit ? [0, 0, 0] : [255 - hue, hue, 128], o);
		} else if (m.t === "button" && m.d) {
			const i = ledIndex(m.col, m.row);
			this.#leds[i] = this.#leds[i] === "1" ? "0" : "1";
		} else if (m.t === "enc") {
			this.#bars[m.i] = Math.max(1, Math.min(128, this.#bars[m.i] + m.n * 4));
		}
	}

	async read() {
		const fb = Buffer.alloc(8 * 128);
		this.#bars.forEach((w, i) => fb.fill(0x7e, i * 128, i * 128 + w));
		const gold = [5, 4].flatMap((i) => [0, 1, 2, 3].map((n) => Math.max(0, Math.min(255, this.#bars[i] * 8 - n * 256))));
		return {
			oled: fb.toString("base64"),
			page: 0,
			pads: this.#pads.toString("base64"),
			leds: this.#leds.join(""),
			gold: Buffer.from(gold).toString("base64"),
			seg: "00000000",
		};
	}
}
