// SPDX-License-Identifier: GPL-3.0-or-later
// Turning knobs by gripping them with thumb and index finger. With the middle finger on the knob as well, it
// is pushed while it turns. Coordinates as in touch.js.

const LOST_MS = 150;
const PUSH_MS = 200; // a middle finger that only passes by does not push

export const wrapAngle = (a) => a - 2 * Math.PI * Math.round(a / (2 * Math.PI));

const dist = (a, b) => Math.hypot(a.x - b.x, a.y - b.y, a.z - b.z);

export class GripTracker {
	#grips = new Map();

	constructor({ encoders, radius, height, detent = (15 * Math.PI) / 180 }) {
		Object.assign(this, { encoders, radius, height, detent });
	}

	#encoderAt(hand, slack) {
		const { thumb, index } = hand;
		const span = Math.hypot(thumb.x - index.x, thumb.y - index.y);
		// Both tips have to be beside the knob, on opposite sides of it, and low enough to hold it.
		if (span < this.radius || span > 5 * this.radius + slack || Math.max(thumb.z, index.z) > this.height + 0.008 + slack) {
			return null;
		}
		const mid = { x: (thumb.x + index.x) / 2, y: (thumb.y + index.y) / 2 };
		return this.encoders.find((e) => Math.hypot(mid.x - e.x, mid.y - e.y) < this.radius + slack) ?? null;
	}

	#pushed(hand, encoder) {
		const m = hand.middle;
		return (
			!!m &&
			m.z < this.height + 0.008 &&
			Math.hypot(m.x - encoder.x, m.y - encoder.y) < this.radius + 0.012 &&
			Math.min(dist(m, hand.index), dist(m, hand.thumb)) < 0.03
		);
	}

	/**
	 * hands: [{ id, thumb, index, middle }]. Returns
	 * { type: "turn", encoder, n } (positive = clockwise) and { type: "push", encoder, down }.
	 */
	update(hands, now) {
		const events = [];
		const seen = new Set();
		for (const hand of hands) {
			let g = this.#grips.get(hand.id);
			// Holding on is easier than grabbing, so that a grip does not flicker.
			const encoder = this.#encoderAt(hand, g ? 0.012 : 0);
			const angle = Math.atan2(hand.index.y - hand.thumb.y, hand.index.x - hand.thumb.x);
			if (!encoder || (g && g.encoder !== encoder)) {
				continue;
			}
			seen.add(hand.id);
			if (!g) {
				g = { encoder, angle, rest: 0, pushed: false, middleSince: null };
				this.#grips.set(hand.id, g);
			}
			g.time = now;
			// Seen from above, clockwise is a falling angle.
			g.rest -= wrapAngle(angle - g.angle);
			g.angle = angle;
			const n = Math.trunc(g.rest / this.detent);
			if (n) {
				g.rest -= n * this.detent;
				events.push({ type: "turn", encoder, n });
			}
			if (this.#pushed(hand, encoder)) {
				g.middleSince ??= now;
				if (!g.pushed && now - g.middleSince >= PUSH_MS) {
					g.pushed = true;
					events.push({ type: "push", encoder, down: true });
				}
			} else {
				g.middleSince = null;
				if (g.pushed) {
					g.pushed = false;
					events.push({ type: "push", encoder, down: false });
				}
			}
		}
		const tracked = new Set(hands.map((h) => h.id));
		for (const [id, g] of this.#grips) {
			// A hand that is seen but no longer grips lets go at once, a lost one after a moment.
			if (!seen.has(id) && (tracked.has(id) || now - g.time > LOST_MS)) {
				events.push(...this.drop(id));
			}
		}
		return events;
	}

	isGripping(id) {
		return this.#grips.has(id);
	}

	drop(id) {
		const g = this.#grips.get(id);
		this.#grips.delete(id);
		return g?.pushed ? [{ type: "push", encoder: g.encoder, down: false }] : [];
	}

	reset() {
		return [...this.#grips.keys()].flatMap((id) => this.drop(id));
	}
}
