import assert from "node:assert/strict";
import { test } from "node:test";
import { Euler, Quaternion, Vector3 } from "three";
import { BUTTONS, COLS, ENCODERS, ENCODER_R, ROWS, hitTest, padCentre } from "../shared/layout.js";
import { decodeOled, parseInput } from "../shared/protocol.js";
import { CORNERS, CornerCapture, solve } from "../web/calibration.js";
import { GripTracker, wrapAngle } from "../web/encoder.js";
import { PressCounter, TouchTracker } from "../web/touch.js";

test("every control is hit at its own centre", () => {
	for (let x = 0; x < COLS; x++) {
		for (let y = 0; y < ROWS; y++) {
			const c = padCentre(x, y);
			assert.equal(hitTest(c.x, c.y)?.key, `pad:${x}:${y}`);
		}
	}
	for (const c of [...BUTTONS, ...ENCODERS]) {
		assert.equal(hitTest(c.x, c.y)?.name, c.name);
	}
	assert.equal(new Set([...BUTTONS, ...ENCODERS].map((c) => `${c.col}:${c.row}`)).size, 34);
	assert.equal(hitTest(1, 1), null);
});

test("input messages are checked", () => {
	const ok = (m) => parseInput(JSON.stringify(m));
	assert.deepEqual(ok({ t: "pad", x: 17, y: 7, d: true, extra: 1 }), { t: "pad", x: 17, y: 7, d: true });
	assert.deepEqual(ok({ t: "enc", i: 5, n: -2 }), { t: "enc", i: 5, n: -2 });
	for (const bad of [
		{ t: "pad", x: 18, y: 0, d: true },
		{ t: "pad", x: "1 1 down\n", y: 0, d: true },
		{ t: "pad", x: 1.5, y: 0, d: true },
		{ t: "button", col: 9, row: 0, d: true },
		{ t: "button", col: 1, row: 0, d: 1 },
		{ t: "enc", i: 6, n: 1 },
		{ t: "enc", i: 0, n: 1000 },
		{ t: "enc", i: 0, n: 0 },
		{ t: "quit" },
		null,
		[],
	]) {
		assert.equal(ok(bad), null, JSON.stringify(bad));
	}
	assert.equal(parseInput("{"), null);
});

test("OLED memory is decoded page by page", () => {
	const mem = new Uint8Array(1024);
	mem[2 * 128 + 5] = 0b1000_0001;
	const shown = decodeOled(mem, 2);
	assert.equal(shown[5], 1);
	assert.equal(shown[7 * 128 + 5], 1);
	assert.equal(shown.reduce((a, b) => a + b), 2);
	assert.equal(decodeOled(mem, 0)[16 * 128 + 5], 1);
});

const tracker = () => new TouchTracker({ hitTest, top: (t) => (t.kind === "encoder" ? 0.014 : 0) });
const at = (p, z, id = "a") => ({ id, x: p.x, y: p.y, z });

test("a touch presses once and needs a clear lift to release", () => {
	const t = tracker();
	const p = padCentre(3, 3);
	const run = (...zs) => zs.flatMap((z, i) => t.update([at(p, z)], i)).map((e) => e.down);
	assert.deepEqual(run(0.03, 0.005, 0.003), [true]);
	assert.deepEqual(run(0.006, 0.002, 0.009, -0.003), []);
	assert.deepEqual(run(0.011), [false]);
});

test("a pressed finger keeps its pad while it slides", () => {
	const t = tracker();
	t.update([at(padCentre(3, 3), 0.02)], 0);
	assert.equal(t.update([at(padCentre(3, 3), 0)], 1)[0].target.key, "pad:3:3");
	assert.deepEqual(t.update([at(padCentre(4, 3), 0)], 2), []);
	assert.equal(t.update([at(padCentre(4, 3), 0.02)], 3)[0].target.key, "pad:3:3");
});

test("entering from the side or appearing on the surface does not press", () => {
	const t = tracker();
	assert.deepEqual(t.update([at({ x: 0.5, y: 0 }, 0)], 0), []);
	assert.deepEqual(t.update([at(padCentre(17, 0), 0)], 1), []);
	assert.deepEqual(tracker().update([at(padCentre(0, 0), 0)], 0), []);
	// Level with the knob's side, above the panel.
	const e = ENCODERS[0];
	const u = tracker();
	u.update([at({ x: e.x + 0.02, y: e.y }, 0.012)], 0);
	assert.deepEqual(u.update([at(e, 0.012)], 1), []);
});

test("chords: fingers are independent, and a short tracking loss does not release", () => {
	const t = tracker();
	const a = padCentre(0, 0);
	const b = padCentre(5, 2);
	t.update([at(a, 0.02, "a"), at(b, 0.02, "b")], 0);
	assert.equal(t.update([at(a, 0, "a"), at(b, 0, "b")], 10).length, 2);
	assert.deepEqual(t.update([at(a, 0, "a")], 100), []);
	const late = t.update([at(a, 0, "a")], 300);
	assert.deepEqual(late.map((e) => [e.down, e.target.key]), [[false, "pad:5:2"]]);
	assert.deepEqual(t.reset().map((e) => e.target.key), ["pad:0:0"]);
});

test("two fingers on one pad are one press", () => {
	const c = new PressCounter();
	const target = { key: "k" };
	const e = (down) => c.filter([{ down, target }]).length;
	assert.deepEqual([e(true), e(true), e(false), e(false), e(false)], [1, 0, 0, 1, 0]);
});

const grip = () => new GripTracker({ encoders: ENCODERS, radius: ENCODER_R, height: 0.014 });
const hand = (e, deg, extra = {}) => {
	const a = (deg * Math.PI) / 180;
	const r = 0.013;
	const on = (s) => ({ x: e.x + s * r * Math.cos(a), y: e.y + s * r * Math.sin(a), z: 0.008 });
	return { id: "right", index: on(1), thumb: on(-1), middle: null, ...extra };
};

test("turning a gripped knob gives detents, also across 180 degrees", () => {
	const g = grip();
	const e = ENCODERS[3];
	let n = 0;
	for (let deg = 160; deg <= 220; deg += 4) {
		n += g.update([hand(e, deg)], deg).reduce((s, v) => s + v.n, 0);
		assert.ok(g.isGripping("right"));
	}
	assert.equal(n, -4, "counter-clockwise by 60 degrees");
	for (let deg = 220; deg >= 160; deg -= 4) {
		n += g.update([hand(e, deg)], 1000).reduce((s, v) => s + v.n, 0);
	}
	assert.ok(Math.abs(n) <= 1, "and back");
	assert.ok(Math.abs(wrapAngle(3.5 * Math.PI) + 0.5 * Math.PI) < 1e-9);
});

test("the middle finger pushes the knob while turning, letting go releases it", () => {
	const g = grip();
	const e = ENCODERS[2];
	const middle = { x: e.x, y: e.y + 0.014, z: 0.008 };
	assert.deepEqual(g.update([hand(e, 0, { middle })], 0), []);
	assert.deepEqual(g.update([hand(e, 0, { middle })], 250).map((v) => v.down), [true]);
	const open = hand(e, 0);
	open.index.x += 0.1;
	assert.deepEqual(g.update([open], 260).map((v) => v.down), [false]);
	assert.ok(!g.isGripping("right"));
});

const corners = ({ noise = 0, scale = 1, tilt = 0.1 } = {}) => {
	// Lying flat: panel x = world x, panel y = away from the player (-z), panel z = up.
	const q = new Quaternion().setFromEuler(new Euler(-Math.PI / 2 + tilt, 0.05, 0.4));
	const pos = new Vector3(0.1, 0.8, -0.4);
	const points = CORNERS.map(({ pad }, i) => {
		const c = padCentre(...pad);
		const p = new Vector3(c.x, c.y, 0).multiplyScalar(scale).applyQuaternion(q).add(pos);
		const s = [1, -1, 1, -1][i] * noise;
		return p.add(new Vector3(s, -s / 2, s / 2));
	});
	return { points, q, pos };
};

test("calibration finds the exact pose", () => {
	const { points, q, pos } = corners({ scale: 1.02 });
	const r = solve(points);
	assert.ok(r.position.distanceTo(pos) < 1e-9);
	assert.ok(r.quaternion.angleTo(q) < 1e-6);
	assert.ok(Math.abs(r.scale - 1.02) < 1e-9 && r.error < 1e-9);
});

test("calibration tolerates noise and rejects wrong points", () => {
	const { points, q, pos } = corners({ noise: 0.003 });
	const r = solve(points);
	assert.ok(r.position.distanceTo(pos) < 0.003);
	assert.ok(r.quaternion.angleTo(q) < 0.02);
	assert.match(solve(corners({ noise: 0.02 }).points).reason, /ungenau|Größe/);
	assert.match(solve([...corners().points].reverse()).reason, /Reihenfolge/);
	assert.match(solve(corners({ scale: 1.4 }).points).reason, /Größe/);
	assert.ok(solve([points[0], points[0], points[0], points[0]]).reason);
});

test("corner capture needs a resting finger and a move between corners", () => {
	const { points } = corners();
	const c = new CornerCapture({ x: 0, y: 1, z: 0 }, 0);
	let now = 0;
	const rest = (p, ms) => {
		let captured = 0;
		for (const end = now + ms; now < end; now += 14) {
			const j = (now % 3) * 0.0004;
			captured += c.update({ x: p.x + j, y: p.y - j, z: p.z }, now).captured ? 1 : 0;
		}
		return captured;
	};
	assert.equal(rest({ x: 0, y: 1, z: 0.01 }, 3000), 0, "the start position does not count");
	assert.equal(rest(points[0], 500), 0);
	assert.equal(rest(points[0], 3000), 1, "one capture however long it rests");
	assert.equal(rest(points[1], 1100) + rest(points[2], 1100) + rest(points[3], 1100), 3);
	assert.ok(solve(c.points).error < 0.002);
	assert.ok(c.update(null, now + 60000).timeout);
});
