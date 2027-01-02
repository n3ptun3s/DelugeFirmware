import assert from "node:assert/strict";
import { readFileSync, statSync } from "node:fs";
import { test } from "node:test";
import { BUTTONS, COLS, ENCODERS, PANEL_H, PANEL_W, ROWS } from "../shared/layout.js";

const asset = (name) => new URL(`../web/assets/${name}`, import.meta.url);

function gltf(name) {
	const b = readFileSync(asset(name));
	assert.equal(b.toString("latin1", 0, 4), "glTF");
	return JSON.parse(b.subarray(20, 20 + b.readUInt32LE(12)));
}

test("the device model has all parts at the heights that touches rely on", () => {
	const g = gltf("deluge.glb");
	const parts = Object.fromEntries(g.nodes.map((n) => {
		const [p] = g.meshes[n.mesh].primitives;
		const { min, max } = g.accessors[p.attributes.POSITION];
		return [n.name, { min, max, triangles: g.accessors[p.indices].count / 3 }];
	}));
	assert.deepEqual(Object.keys(parts).sort(), ["body", "button", "frame", "knob", "mark", "pad", "plate"]);
	const near = (a, b) => assert.ok(Math.abs(a - b) < 2e-4, `${a} is not ${b}`);
	near(parts.pad.max[2], 0);
	near(parts.button.max[2], 0);
	near(parts.knob.max[2], 0.014);
	assert.ok(parts.plate.max[2] < 0 && parts.body.max[2] < parts.plate.max[2]);
	near(parts.body.max[0] - parts.body.min[0], PANEL_W);
	near(-2 * parts.body.min[1], PANEL_H);

	const n = { pad: COLS * ROWS, button: BUTTONS.length, knob: ENCODERS.length + 1, mark: ENCODERS.length + 1 };
	const total = Object.entries(parts).reduce((s, [k, p]) => s + p.triangles * (n[k] ?? 1), 0);
	assert.ok(total < 50000, `${total} triangles`);
});

test("the hand models have a bone for every joint the page uses", () => {
	for (const side of ["left", "right"]) {
		const g = gltf(`hand-${side}.glb`);
		const bones = g.skins[0].joints.map((j) => g.nodes[j].name);
		assert.equal(bones.length, 25);
		for (const tip of ["wrist", "thumb-tip", "index-finger-tip", "middle-finger-tip", "ring-finger-tip", "pinky-finger-tip"]) {
			assert.ok(bones.includes(tip), tip);
		}
	}
});

test("the assets stay small", () => {
	const size = ["deluge.glb", "faceplate.webp", "hand-left.glb", "hand-right.glb"].reduce((s, f) => s + statSync(asset(f)).size, 0);
	assert.ok(size < 2_000_000, `${size} bytes`);
});
