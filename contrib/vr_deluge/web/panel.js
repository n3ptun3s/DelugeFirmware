// SPDX-License-Identifier: GPL-3.0-or-later
// Draws the front panel. Group space = panel space of shared/layout.js.
import * as THREE from "three";
import { GLTFLoader } from "three/addons/loaders/GLTFLoader.js";
import {
	BUTTONS, BUTTON_R, COLS, ENCODERS, ENCODER_R, GOLD_LEDS, MASTER_VOL, M_PER_PX, OLED, PAD_SIZE, ROWS,
	padCentre,
} from "../shared/layout.js";
import { bytesFromBase64, decodeOled, ledIndex, padOffset } from "../shared/protocol.js";

export const KNOB_H = 0.014;
const PLATE = -0.0025; // height of the front plate, as in tools/build_panel.py
const OFF = new THREE.Color(0x24262a);
const CAP = new THREE.Color(0xb9b6ae);

// Segment rectangles of a digit in a 10x16 cell, by bit of the mask: g f e d c b a dp.
const SEGMENTS = [[2, 7, 6, 2], [0, 2, 2, 5], [0, 9, 2, 5], [2, 14, 6, 2], [8, 9, 2, 5], [8, 2, 2, 5], [2, 0, 6, 2], [11, 14, 2, 2]];

/** One mesh drawn at many places, each with its own colour. */
function instances(geometry, material, places, z = 0) {
	const mesh = new THREE.InstancedMesh(geometry, material, places.length);
	const m = new THREE.Matrix4();
	places.forEach((p, i) => {
		mesh.setMatrixAt(i, m.makeTranslation(p.x, p.y, z));
		mesh.setColorAt(i, OFF);
	});
	mesh.frustumCulled = false;
	return mesh;
}

/** The modelled parts by name: pad, button, knob, mark, body, plate, frame. */
export async function loadModel() {
	const [gltf, faceplate] = await Promise.all([
		new GLTFLoader().loadAsync("/assets/deluge.glb"),
		new THREE.TextureLoader().loadAsync("/assets/faceplate.webp"),
	]);
	faceplate.colorSpace = THREE.SRGBColorSpace;
	faceplate.anisotropy = 8;
	// The plate's texture coordinates come from a glTF file, which counts v from the top.
	faceplate.flipY = false;
	const parts = {};
	gltf.scene.traverse((o) => o.isMesh && (parts[o.name] = o.geometry));
	return { parts, faceplate };
}

export class Panel extends THREE.Group {
	#color = new THREE.Color();

	constructor({ parts, faceplate }) {
		super();
		this.plate = new THREE.Mesh(parts.plate, new THREE.MeshPhongMaterial({ map: faceplate, specular: 0x222222, shininess: 20, transparent: true }));
		this.plate.renderOrder = -1;
		this.body = new THREE.Mesh(parts.body, new THREE.MeshPhongMaterial({ color: 0x25272b, specular: 0x333333, shininess: 25, vertexColors: true }));
		const frame = new THREE.Mesh(parts.frame, new THREE.MeshPhongMaterial({ color: 0x0c0d0f, specular: 0x555555, shininess: 60 }));
		this.add(this.plate, this.body, frame);

		const pads = [];
		for (let x = 0; x < COLS; x++) {
			for (let y = 0; y < ROWS; y++) {
				pads.push(padCentre(x, y));
			}
		}
		// Pads and buttons glow by themselves. Their shape shows through the brightness stored in the model.
		const glowing = new THREE.MeshBasicMaterial({ vertexColors: true });
		this.pads = instances(parts.pad, glowing, pads);
		this.buttons = instances(parts.button, glowing, BUTTONS);
		const led = new THREE.PlaneGeometry(20 * M_PER_PX, 20 * M_PER_PX);
		this.gold = instances(led, new THREE.MeshBasicMaterial(), GOLD_LEDS.flat(), PLATE + 0.0002);
		this.add(this.pads, this.buttons, this.gold);

		const knobs = [...ENCODERS, { ...MASTER_VOL, name: "MASTER_VOL", gold: true }];
		this.knobs = knobs.map((k) => ({ ...k, angle: 0 }));
		this.caps = instances(parts.knob, new THREE.MeshPhongMaterial({ specular: 0x444444, shininess: 45, vertexColors: true }), knobs);
		this.marks = instances(parts.mark, new THREE.MeshBasicMaterial(), knobs);
		knobs.forEach((k, i) => {
			this.caps.setColorAt(i, this.#color.set(k.gold ? 0xc8922c : 0x2b2d31));
			this.marks.setColorAt(i, this.#color.set(0xf2efe6));
		});
		this.add(this.caps, this.marks);

		const sun = new THREE.DirectionalLight(0xffffff, 1.6);
		sun.position.set(-0.4, 0.7, 1);
		this.add(sun, sun.target);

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
		screen.position.set(OLED.x, OLED.y, PLATE + 0.0003);
		this.add(screen);

		// Rings show what each fingertip is over.
		this.rings = Array.from({ length: 10 }, () => {
			const ring = new THREE.Mesh(
				new THREE.RingGeometry(0.85, 1, 32),
				new THREE.MeshBasicMaterial({ color: 0xffffff, transparent: true, depthTest: false }),
			);
			ring.visible = false;
			ring.renderOrder = 5;
			this.add(ring);
			return ring;
		});
		this.show({}, {});
	}

	set opacity(v) {
		this.plate.material.opacity = v;
		this.plate.material.depthWrite = v === 1;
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
		const i = this.knobs.findIndex((k) => k.name === encoder.name);
		const k = this.knobs[i];
		k.angle -= (n * 15 * Math.PI) / 180;
		const m = new THREE.Matrix4().makeRotationZ(k.angle).setPosition(k.x, k.y, 0);
		for (const mesh of [this.caps, this.marks]) {
			mesh.setMatrixAt(i, m);
			mesh.instanceMatrix.needsUpdate = true;
		}
	}

	/** hovers: from TouchTracker.hovers() */
	showTouches(hovers) {
		this.rings.forEach((ring, i) => {
			const h = hovers[i];
			ring.visible = !!h && (h.pressed || h.z < 0.05);
			if (ring.visible) {
				const { kind, x, y } = h.target;
				const r = kind === "pad" ? PAD_SIZE * 0.72 : kind === "button" ? BUTTON_R * 1.4 : ENCODER_R * 1.15;
				ring.position.set(x, y, kind === "encoder" ? KNOB_H + 0.001 : 0.0005);
				ring.scale.setScalar(r);
				ring.material.color.set(h.pressed ? 0xffb000 : 0xffffff);
				ring.material.opacity = h.pressed ? 1 : 0.45;
			}
		});
	}
}
