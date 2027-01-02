// SPDX-License-Identifier: GPL-2.0-or-later
// Front-panel geometry. The pixel positions and matrix coordinates are taken from delugemu
// (src/include/hw/display/deluge_skin_controls.h and deluge_skin_layout.h, (c) 2026 delugemu contributors,
// GPL-2.0-or-later): https://github.com/SynthstromAudible/delugemu
//
// Panel space: metres at the size of the real device, origin in the middle of the panel,
// x to the right, y away from the player, z up out of the surface.

export const IMAGE_W = 2256;
export const IMAGE_H = 1584;
export const DEVICE_WIDTH = 0.305;
export const M_PER_PX = DEVICE_WIDTH / IMAGE_W;
export const PANEL_W = IMAGE_W * M_PER_PX;
export const PANEL_H = IMAGE_H * M_PER_PX;

export const COLS = 18;
export const ROWS = 8;
export const PAD_PITCH = 119 * M_PER_PX;
export const PAD_SIZE = 78 * M_PER_PX;

export const px2m = (px, py) => ({ x: (px - IMAGE_W / 2) * M_PER_PX, y: (IMAGE_H / 2 - py) * M_PER_PX });

/** Centre of pad (x, y): columns 0..15 are the main grid, 16/17 the sidebar; row 0 is at the bottom. */
export function padCentre(x, y) {
	const px = x < 16 ? 98 + x * 119 : 2073 + (x - 16) * 119;
	return px2m(px, 632 + (ROWS - 1 - y) * 119);
}

const AMBER = 0xff6e00;
const GREEN = 0x90eb00;
const RED = 0xeb1414;
const BLUE = 0x3232ff;

// name, matrix column, matrix row, centre x, centre y, LED colour
export const BUTTONS = [
	["MOD0", 1, 0, 321, 332, AMBER],
	["MOD1", 1, 1, 412, 332, AMBER],
	["MOD2", 1, 2, 503, 332, AMBER],
	["MOD3", 1, 3, 593, 332, AMBER],
	["MOD4", 2, 0, 684, 332, AMBER],
	["MOD5", 2, 1, 775, 332, AMBER],
	["MOD6", 2, 2, 865, 332, AMBER],
	["MOD7", 2, 3, 956, 332, AMBER],
	["AFFECT_ENTIRE", 3, 0, 684, 468, AMBER],
	["SESSION_VIEW", 3, 1, 865, 424, BLUE],
	["CLIP_VIEW", 3, 2, 865, 515, BLUE],
	["KEYBOARD", 3, 3, 1045, 516, BLUE],
	["SYNTH", 5, 0, 1187, 424, RED],
	["KIT", 5, 1, 1268, 424, RED],
	["MIDI", 5, 2, 1350, 424, RED],
	["CV", 5, 3, 1432, 424, RED],
	["SCALE_MODE", 6, 0, 1205, 515, BLUE],
	["CROSS_SCREEN", 6, 2, 1350, 515, BLUE],
	["BACK", 7, 1, 1529, 241, RED],
	["LOAD", 6, 1, 1529, 332, RED],
	["SAVE", 6, 3, 1529, 424, RED],
	["LEARN", 7, 0, 1529, 515, BLUE],
	["TAP_TEMPO", 7, 3, 1812, 332, GREEN],
	["SYNC_SCALING", 7, 2, 1812, 424, BLUE],
	["TRIPLETS", 8, 1, 1812, 515, BLUE],
	["PLAY", 8, 3, 2072, 332, GREEN],
	["RECORD", 8, 2, 2072, 424, RED],
	["SHIFT", 8, 0, 2072, 515, BLUE],
].map(([name, col, row, px, py, color]) => ({ name, col, row, color, ...px2m(px, py) }));

// name, matrix column and row of the push switch, encoder index of the firmware, centre, gold
export const ENCODERS = [
	["Y_ENC", 0, 0, 0, 94, 469, false],
	["X_ENC", 0, 1, 1, 321, 196, false],
	["TEMPO_ENC", 4, 1, 2, 1811, 196, false],
	["SELECT_ENC", 4, 3, 3, 1067, 331, false],
	["MOD_ENCODER_1", 0, 3, 4, 775, 196, true],
	["MOD_ENCODER_0", 0, 2, 5, 549, 469, true],
].map(([name, col, row, index, px, py, gold]) => ({ name, col, row, index, gold, ...px2m(px, py) }));

/** The master volume has no scripted input in the emulator, so it is only drawn. */
export const MASTER_VOL = px2m(2073, 196);

export const BUTTON_R = 24 * M_PER_PX;
export const ENCODER_R = 60 * M_PER_PX;

// Level LEDs beside the gold knobs; index = [which][led], led 0 at the bottom.
export const GOLD_LEDS = [
	[523, 486, 449, 412].map((py) => px2m(446, py)),
	[251, 214, 177, 140].map((py) => px2m(671, py)),
];

// The aperture of the display on the panel (128x48 pixels are drawn inside).
export const OLED = { ...px2m(1299, 316), w: 300 * M_PER_PX, h: 98 * M_PER_PX };

/** What lies under a point of the panel: { kind: "pad"|"button"|"encoder", key, ... } or null. */
export function hitTest(x, y) {
	for (const e of ENCODERS) {
		if (Math.hypot(x - e.x, y - e.y) <= ENCODER_R) {
			return { kind: "encoder", key: `button:${e.col}:${e.row}`, ...e };
		}
	}
	// Buttons are small: take the nearest one within a generous radius.
	let best = null;
	let bestD = 40 * M_PER_PX;
	for (const b of BUTTONS) {
		const d = Math.hypot(x - b.x, y - b.y);
		if (d <= bestD) {
			best = b;
			bestD = d;
		}
	}
	if (best) {
		return { kind: "button", key: `button:${best.col}:${best.row}`, ...best };
	}
	for (let col = 0; col < COLS; col++) {
		for (let row = 0; row < ROWS; row++) {
			const c = padCentre(col, row);
			if (Math.abs(x - c.x) <= PAD_PITCH / 2 && Math.abs(y - c.y) <= PAD_PITCH / 2) {
				return { kind: "pad", key: `pad:${col}:${row}`, col, row, ...c };
			}
		}
	}
	return null;
}
