// SPDX-License-Identifier: GPL-3.0-or-later
// Finds the real device from the touched centres of its four corner pads.
import { Matrix4, Quaternion, Vector3 } from "three";
import { padCentre } from "../shared/layout.js";

export const CORNERS = [
	{ label: "hinten links", pad: [0, 7] },
	{ label: "hinten rechts", pad: [17, 7] },
	{ label: "vorne rechts", pad: [17, 0] },
	{ label: "vorne links", pad: [0, 0] },
];

const local = CORNERS.map(({ pad }) => {
	const c = padCentre(...pad);
	return new Vector3(c.x, c.y, 0);
});

/**
 * points: four world positions in the order of CORNERS.
 * Returns { position, quaternion, scale, error } (error = worst deviation in metres), or { reason } if the
 * points cannot be the corner pads of a Deluge lying in front of the player.
 */
export function solve(points) {
	const q = points.map((p) => new Vector3(p.x, p.y, p.z));
	const edge = (a, b, c, d) => new Vector3().subVectors(q[a], q[b]).add(q[c]).sub(q[d]);
	const ex = edge(1, 0, 2, 3).normalize();
	const ey = edge(0, 3, 1, 2).normalize();
	// Make the axes perpendicular, spreading the error evenly over both.
	const sum = new Vector3().addVectors(ex, ey).normalize();
	const diff = new Vector3().subVectors(ex, ey);
	diff.addScaledVector(sum, -diff.dot(sum)).normalize();
	const x = new Vector3().addVectors(sum, diff).normalize();
	const y = new Vector3().subVectors(sum, diff).normalize();
	const z = new Vector3().crossVectors(x, y);
	if (!(z.y > 0.5)) {
		return { reason: "Reihenfolge der Ecken stimmt nicht" };
	}
	const quaternion = new Quaternion().setFromRotationMatrix(new Matrix4().makeBasis(x, y, z));

	const centre = (v) => v.reduce((s, p) => s.add(p), new Vector3()).divideScalar(4);
	const lc = centre(local);
	const wc = centre(q);
	let num = 0;
	let den = 0;
	local.forEach((l, i) => {
		const r = l.clone().sub(lc).applyQuaternion(quaternion);
		num += r.dot(q[i].clone().sub(wc));
		den += r.lengthSq();
	});
	const scale = num / den;
	if (!(scale > 0.85 && scale < 1.15)) {
		return { reason: `Größe passt nicht (${Math.round(scale * 100)} %)` };
	}
	const position = wc.clone().sub(lc.clone().multiplyScalar(scale).applyQuaternion(quaternion));
	const error = Math.max(
		...local.map((l, i) => l.clone().multiplyScalar(scale).applyQuaternion(quaternion).add(position).distanceTo(q[i])),
	);
	if (error > 0.01) {
		return { reason: `Ecken zu ungenau (${Math.round(error * 1000)} mm)` };
	}
	return { position, quaternion, scale, error };
}

const HOLD_MS = 1000;
const STILL = 0.004; // a resting fingertip moves less than this
const APART = 0.05; // and has to travel this far before the next corner counts
const TIMEOUT_MS = 45000;

/** Collects the four corners: each one counts once the fingertip has rested on it for a second. */
export class CornerCapture {
	points = [];
	#samples = [];
	#last;

	/** start: where the finger is now, so that it has to move to the first corner before anything counts. */
	constructor(start, now) {
		this.#last = start;
		this.#deadline = now + TIMEOUT_MS;
	}
	#deadline;

	/** tip: world position, or null while the hand is not tracked. */
	update(tip, now) {
		if (now > this.#deadline) {
			return { timeout: true };
		}
		if (!tip || (this.#last && dist(tip, this.#last) < APART)) {
			this.#samples = [];
			return { progress: 0 };
		}
		this.#samples.push({ x: tip.x, y: tip.y, z: tip.z, t: now });
		let mean = average(this.#samples);
		if (dist(tip, mean) > STILL) {
			this.#samples = [this.#samples.at(-1)];
			mean = tip;
		}
		const progress = Math.min(1, (now - this.#samples[0].t) / HOLD_MS);
		if (progress < 1) {
			return { progress };
		}
		// The start of the touch is still settling, so use the second half.
		const point = average(this.#samples.slice(this.#samples.length >> 1));
		this.points.push(point);
		this.#last = point;
		this.#samples = [];
		this.#deadline = now + TIMEOUT_MS;
		return { progress: 0, captured: true, done: this.points.length === 4 };
	}
}

const dist = (a, b) => Math.hypot(a.x - b.x, a.y - b.y, a.z - b.z);

function average(p) {
	const s = p.reduce((a, b) => ({ x: a.x + b.x, y: a.y + b.y, z: a.z + b.z }), { x: 0, y: 0, z: 0 });
	return { x: s.x / p.length, y: s.y / p.length, z: s.z / p.length };
}
