// SPDX-License-Identifier: GPL-3.0-or-later
// Draws the front panel. Group space = panel space of shared/layout.js.
import * as THREE from "three";
import {
	BUTTONS, BUTTON_R, COLS, ENCODERS, ENCODER_R, GOLD_LEDS, MASTER_VOL, M_PER_PX, OLED, PAD_SIZE, PANEL_H, PANEL_W, ROWS,
	padCentre,
} from "../shared/layout.js";
import { bytesFromBase64, decodeOled, ledIndex, padOffset } from "../shared/protocol.js";

export const KNOB_H = 0.014;
const OFF = new THREE.Color(0x24262a);
const CAP = new THREE.Color(0xb9b6ae);

// Segment rectangles of a digit in a 10x16 cell, by bit of the mask: g f e d c b a dp.
const SEGMENTS = [[2, 7, 6, 2], [0, 2, 2, 5], [0, 9, 2, 5], [2, 14, 6, 2], [8, 9, 2, 5], [8, 2, 2, 5], [2, 0, 6, 2], [11, 14, 2, 2]];

function roundedSquare(size, r) {
	const s = new THREE.Shape();
	const h = size / 2;
	s.moveTo(-h + r, -h).lineTo(h - r, -h).quadraticCurveTo(h, -h, h, -h + r);
	s.lineTo(h, h - r).quadraticCurveTo(h, h, h - r, h).lineTo(-h + r, h).quadraticCurveTo(-h, h, -h, h - r);
	s.lineTo(-h, -h + r).quadraticCurveTo(-h, -h, -h + r, -h);
	return new THREE.ShapeGeometry(s, 4);
}

/** Instanced flat shapes, each with its own colour. */
function instances(geometry, places, z) {
	const mesh = new THREE.InstancedMesh(geometry, new THREE.MeshBasicMaterial(), places.length);
	const m = new THREE.Matrix4();
	places.forEach((p, i) => {
		mesh.setMatrixAt(i, m.makeTranslation(p.x, p.y, z));
		mesh.setColorAt(i, OFF);
	});
	mesh.frustumCulled = false;
	return mesh;
}

export class Panel extends THREE.Group {
	#color = new THREE.Color();

	constructor() {
		super();
		const texture = new THREE.TextureLoader().load("/assets/panel.png");
		texture.colorSpace = THREE.SRGBColorSpace;
		texture.anisotropy = 8;
		this.base = new THREE.Mesh(
			new THREE.PlaneGeometry(PANEL_W, PANEL_H),
			new THREE.MeshBasicMaterial({ map: texture, transparent: true }),
		);
		this.base.position.z = -0.0006;
		this.base.renderOrder = -1;
		this.add(this.base);

		const pads = [];
		for (let x = 0; x < COLS; x++) {
			for (let y = 0; y < ROWS; y++) {
				pads.push(padCentre(x, y));
			}
		}
		this.pads = instances(roundedSquare(PAD_SIZE, 10 * M_PER_PX), pads, 0);
		this.buttons = instances(new THREE.CircleGeometry(BUTTON_R * 0.92, 24), BUTTONS, 0);
		const led = new THREE.PlaneGeometry(20 * M_PER_PX, 20 * M_PER_PX);
		this.gold = instances(led, GOLD_LEDS.flat(), 0);
		this.add(this.pads, this.buttons, this.gold);

		const knob = new THREE.CylinderGeometry(ENCODER_R * 0.95, ENCODER_R, KNOB_H, 32).rotateX(Math.PI / 2);
		const mark = new THREE.BoxGeometry(0.0012, ENCODER_R * 0.7, 0.0006);
		this.knobs = new Map();
		for (const e of [...ENCODERS, { ...MASTER_VOL, name: "MASTER_VOL", gold: true }]) {
			const mesh = new THREE.Mesh(knob, new THREE.MeshLambertMaterial({ color: e.gold ? 0xb98a2f : 0x33353a }));
			mesh.position.set(e.x, e.y, KNOB_H / 2);
			const line = new THREE.Mesh(mark, new THREE.MeshBasicMaterial({ color: 0xf2efe6 }));
			line.position.set(0, ENCODER_R * 0.5, KNOB_H / 2);
			mesh.add(line);
			this.add(mesh);
			this.knobs.set(e.name, mesh);
		}
		const sun = new THREE.DirectionalLight(0xffffff, 1.8);
		sun.position.set(-0.3, 0.4, 1);
		this.add(sun, sun.target, new THREE.AmbientLight(0xffffff, 1.2));

		// The display is drawn enlarged, so that it stays readable when the headset scales it down.
		this.canvas = new OffscreenCanvas(128 * 6, 48 * 6);
		this.ctx = this.canvas.getContext("2d");
		this.oledTexture = new THREE.CanvasTexture(this.canvas);
		this.oledTexture.colorSpace = THREE.SRGBColorSpace;
		this.oledTexture.anisotropy = 8;
		const screen = new THREE.Mesh(
			new THREE.PlaneGeometry(OLED.w, OLED.h),
			new THREE.MeshBasicMaterial({ map: this.oledTexture }),
		);
		screen.position.set(OLED.x, OLED.y, 0);
		this.add(screen);

		// Rings show what each fingertip is over.
		this.rings = Array.from({ length: 10 }, () => {
			const ring = new THREE.Mesh(
				new THREE.RingGeometry(0.85, 1, 32),
				new THREE.MeshBasicMaterial({ color: 0xffffff, transparent: true, depthTest: false }),
			);
			ring.visible = false;
			this.add(ring);
			return ring;
		});
		this.show({}, {});
	}

	set opacity(v) {
		this.base.material.opacity = v;
	}

	/** state = everything known, changed = the part that is new. An empty state turns the panel dark. */
	show(state, changed) {
		const blank = !state.pads;
		if (changed.pads || blank) {
			const rgb = blank ? new Uint8Array(COLS * ROWS * 3) : bytesFromBase64(state.pads);
			for (let x = 0; x < COLS; x++) {
				for (let y = 0; y < ROWS; y++) {
					const o = padOffset(x, y);
					const c = this.#color.setRGB(rgb[o] / 255, rgb[o + 1] / 255, rgb[o + 2] / 255, THREE.SRGBColorSpace);
					// An unlit pad is still visible as a body.
					c.setRGB(Math.max(c.r, OFF.r), Math.max(c.g, OFF.g), Math.max(c.b, OFF.b));
					this.pads.setColorAt(x * ROWS + y, c);
				}
			}
			this.pads.instanceColor.needsUpdate = true;
		}
		if (changed.leds || blank) {
			BUTTONS.forEach((b, i) => {
				const on = state.leds?.[ledIndex(b.col, b.row)] === "1";
				this.buttons.setColorAt(i, on ? this.#color.set(b.color) : CAP);
			});
			this.buttons.instanceColor.needsUpdate = true;
		}
		if (changed.gold || blank) {
			const level = state.gold ? bytesFromBase64(state.gold) : new Uint8Array(8);
			for (let i = 0; i < 8; i++) {
				this.gold.setColorAt(i, this.#color.set(0xffa000).multiplyScalar(level[i] / 255).lerp(OFF, 1 - level[i] / 255));
			}
			this.gold.instanceColor.needsUpdate = true;
		}
		if (changed.oled || changed.page !== undefined || changed.seg || blank) {
			this.#drawDisplay(state);
		}
	}

	#drawDisplay(state) {
		const { ctx } = this;
		ctx.fillStyle = "#050607";
		ctx.fillRect(0, 0, this.canvas.width, this.canvas.height);
		const px = state.oled ? decodeOled(bytesFromBase64(state.oled), state.page) : null;
		if (px?.includes(1)) {
			ctx.fillStyle = "#f4f6ff";
			for (let i = 0; i < px.length; i++) {
				if (px[i]) {
					ctx.fillRect((i % 128) * 6, Math.floor(i / 128) * 6, 6, 6);
				}
			}
		} else if (state.seg) {
			// Firmware for the numeric display leaves the OLED empty.
			ctx.fillStyle = "#ff3b1f";
			for (let d = 0; d < 4; d++) {
				const mask = parseInt(state.seg.slice(d * 2, d * 2 + 2), 16);
				SEGMENTS.forEach(([x, y, w, h], bit) => {
					if (mask & (1 << bit)) {
						ctx.fillRect(130 + d * 135 + x * 9, 60 + y * 10, w * 9, h * 10);
					}
				});
			}
		}
		this.oledTexture.needsUpdate = true;
	}

	turn(encoder, n) {
		this.knobs.get(encoder.name).rotation.z -= (n * 15 * Math.PI) / 180;
	}

	/** hovers: from TouchTracker.hovers() */
	showTouches(hovers) {
		this.rings.forEach((ring, i) => {
			const h = hovers[i];
			ring.visible = !!h && (h.pressed || h.z < 0.05);
			if (ring.visible) {
				const { kind, x, y } = h.target;
				const r = kind === "pad" ? PAD_SIZE * 0.72 : kind === "button" ? BUTTON_R * 1.4 : ENCODER_R * 1.15;
				ring.position.set(x, y, kind === "encoder" ? KNOB_H + 0.001 : 0.0008);
				ring.scale.setScalar(r);
				ring.material.color.set(h.pressed ? 0xffb000 : 0xffffff);
				ring.material.opacity = h.pressed ? 1 : 0.45;
			}
		});
	}
}
