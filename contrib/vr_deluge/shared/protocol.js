// SPDX-License-Identifier: GPL-3.0-or-later
// Messages between the page and whatever runs the firmware. Nothing in here is specific to QEMU, so the
// bridge can be replaced by another backend later.
//
// page -> bridge   { t: "pad", x, y, d }        d: true = down, false = up
//                  { t: "button", col, row, d } also the push switch of an encoder
//                  { t: "enc", i, n }           n detents, positive = clockwise
// bridge -> page   { t: "status", connected }
//                  { t: "state", oled?, page?, pads?, leds?, gold?, seg? }   only what changed

const int = (v, lo, hi) => Number.isInteger(v) && v >= lo && v <= hi;

/** Parse and check one message from the page. Returns a clean message, or null if it is not valid. */
export function parseInput(text) {
	let m;
	try {
		m = JSON.parse(text);
	} catch {
		return null;
	}
	if (m === null || typeof m !== "object") {
		return null;
	}
	if (m.t === "pad" && int(m.x, 0, 17) && int(m.y, 0, 7) && typeof m.d === "boolean") {
		return { t: "pad", x: m.x, y: m.y, d: m.d };
	}
	if (m.t === "button" && int(m.col, 0, 8) && int(m.row, 0, 3) && typeof m.d === "boolean") {
		return { t: "button", col: m.col, row: m.row, d: m.d };
	}
	if (m.t === "enc" && int(m.i, 0, 5) && int(m.n, -16, 16) && m.n !== 0) {
		return { t: "enc", i: m.i, n: m.n };
	}
	return null;
}

export function bytesFromBase64(b64) {
	const bin = atob(b64);
	const out = new Uint8Array(bin.length);
	for (let i = 0; i < bin.length; i++) {
		out[i] = bin.charCodeAt(i);
	}
	return out;
}

/** OLED memory (8 pages of 128 columns, bit 0 on top) to 128x48 bytes of 0/1; `page` is the first page shown. */
export function decodeOled(bytes, page = 0) {
	const out = new Uint8Array(128 * 48);
	for (let y = 0; y < 48; y++) {
		const p = page + (y >> 3);
		if (p >= 8) {
			break;
		}
		for (let x = 0; x < 128; x++) {
			out[y * 128 + x] = (bytes[p * 128 + x] >> (y & 7)) & 1;
		}
	}
	return out;
}

/** Offset of a pad's RGB triple in the pad image, which is stored column by column. */
export const padOffset = (x, y) => (x * 8 + y) * 3;
/** Index of an indicator LED in the "leds" string. */
export const ledIndex = (col, row) => col + 9 * row;
