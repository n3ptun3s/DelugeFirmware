// SPDX-License-Identifier: GPL-3.0-or-later
// Board with buttons behind the panel, poked with a fingertip. Also the label that guides the calibration.
import * as THREE from "three";

const W = 0.3;
const H = 0.1;
const PX = 4000; // per metre
const LINE = 0.022;

const ROWS = [
	[
		["calibrate", "Einmessen"],
		["free", "Frei platzieren"],
		["fingers", (s) => (s.allFingers ? "Alle Finger" : "Nur Zeigefinger")],
		["glass", (s) => (s.glass ? "Panel: Glas" : "Panel: deckend")],
		["exit", "Beenden"],
	],
	[
		["left", "←"], ["right", "→"], ["away", "↑"], ["near", "↓"],
		["up", "höher"], ["down", "tiefer"], ["ccw", "↺"], ["cw", "↻"],
		["smaller", "−"], ["bigger", "+"],
	],
];

export class Menu extends THREE.Group {
	constructor() {
		super();
		this.canvas = new OffscreenCanvas(W * PX, H * PX);
		this.ctx = this.canvas.getContext("2d");
		this.texture = new THREE.CanvasTexture(this.canvas);
		this.texture.colorSpace = THREE.SRGBColorSpace;
		this.texture.anisotropy = 8;
		this.add(new THREE.Mesh(new THREE.PlaneGeometry(W, H), new THREE.MeshBasicMaterial({ map: this.texture })));
		this.buttons = ROWS.flatMap((row, r) => {
			const gap = 0.004;
			const w = (W - gap * (row.length + 1)) / row.length;
			const h = (H - LINE - gap * 3) / 2;
			return row.map(([key, label], i) => ({
				key, label, w, h,
				x: -W / 2 + gap + w / 2 + i * (w + gap),
				y: H / 2 - LINE - gap - h / 2 - r * (h + gap),
			}));
		});
	}

	hitTest = (x, y) => this.buttons.find((b) => Math.abs(x - b.x) <= b.w / 2 && Math.abs(y - b.y) <= b.h / 2) ?? null;

	/** view: { text, pressed, allFingers, glass } */
	draw(view) {
		const signature = JSON.stringify(view);
		if (signature === this.drawn) {
			return;
		}
		this.drawn = signature;
		const { ctx } = this;
		ctx.setTransform(1, 0, 0, 1, 0, 0);
		ctx.fillStyle = "#121316";
		ctx.fillRect(0, 0, this.canvas.width, this.canvas.height);
		ctx.setTransform(PX, 0, 0, PX, (W / 2) * PX, (H / 2) * PX);
		ctx.textAlign = "center";
		ctx.textBaseline = "middle";
		const text = (s, x, y, size, maxW) => {
			ctx.save();
			ctx.translate(x, y);
			ctx.scale(size / 100, size / 100);
			ctx.font = "600 100px system-ui, sans-serif";
			ctx.fillText(s, 0, 0, (maxW / size) * 100);
			ctx.restore();
		};
		ctx.fillStyle = "#e8e6e1";
		text(view.text, 0, -H / 2 + LINE / 2 + 0.002, 0.009, W - 0.02);
		for (const b of this.buttons) {
			ctx.fillStyle = view.pressed === b.key ? "#ffb000" : "#2c2f35";
			ctx.beginPath();
			ctx.roundRect(b.x - b.w / 2, -b.y - b.h / 2, b.w, b.h, 0.004);
			ctx.fill();
			ctx.fillStyle = view.pressed === b.key ? "#1b1400" : "#e8e6e1";
			const label = typeof b.label === "function" ? b.label(view) : b.label;
			text(label, b.x, -b.y, label.length === 1 ? 0.014 : 0.0075, b.w - 0.003);
		}
		this.texture.needsUpdate = true;
	}
}

/** Text that always faces the viewer, with a progress bar under it. */
export class Label extends THREE.Sprite {
	constructor() {
		const canvas = new OffscreenCanvas(1024, 192);
		const map = new THREE.CanvasTexture(canvas);
		map.colorSpace = THREE.SRGBColorSpace;
		super(new THREE.SpriteMaterial({ map, depthTest: false }));
		this.ctx = canvas.getContext("2d");
		this.scale.set(0.2, 0.0375, 1);
		this.visible = false;
	}

	draw(text, progress) {
		const signature = `${text}|${progress.toFixed(2)}`;
		if (signature === this.drawn) {
			return;
		}
		this.drawn = signature;
		const { ctx } = this;
		ctx.fillStyle = "#121316";
		ctx.fillRect(0, 0, 1024, 192);
		ctx.fillStyle = "#e8e6e1";
		ctx.font = "600 62px system-ui, sans-serif";
		ctx.textAlign = "center";
		ctx.textBaseline = "middle";
		ctx.fillText(text, 512, 84, 980);
		ctx.fillStyle = "#ffb000";
		ctx.fillRect(0, 168, 1024 * progress, 24);
		this.material.map.needsUpdate = true;
	}
}
