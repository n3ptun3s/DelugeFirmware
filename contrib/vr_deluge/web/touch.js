// SPDX-License-Identifier: GPL-3.0-or-later
// Turns fingertip positions into presses. All coordinates are in the space of the touched panel (metres,
// z = height over its surface).

const LOST_MS = 150; // hand tracking drops out now and then: keep a press that long

export class TouchTracker {
	#tips = new Map();

	/**
	 * hitTest(x, y) -> target or null, each target with a unique `key`
	 * top(target)   -> height of its touch surface
	 * press/release -> heights over that surface; the gap between them keeps a trembling finger from retriggering
	 */
	constructor({ hitTest, top = () => 0, press = 0.004, release = 0.01 }) {
		Object.assign(this, { hitTest, top, press, release });
	}

	/** tips: [{ id, x, y, z }]. Returns [{ down, target, id }]. */
	update(tips, now) {
		const events = [];
		const seen = new Set();
		for (const tip of tips) {
			seen.add(tip.id);
			const t = this.#tips.get(tip.id) ?? { z: null, target: null, hover: null };
			this.#tips.set(tip.id, t);
			t.time = now;
			t.hover = this.hitTest(tip.x, tip.y);
			if (t.target) {
				// A pressed finger stays on its control until it lifts, wherever it drifts.
				if (tip.z - this.top(t.target) > this.release) {
					events.push({ down: false, target: t.target, id: tip.id });
					t.target = null;
				}
			} else if (t.hover && t.z !== null) {
				// Only a finger coming from above presses. One that enters from the side does not.
				const top = this.top(t.hover);
				if (t.z - top > this.press && tip.z - top <= this.press) {
					t.target = t.hover;
					events.push({ down: true, target: t.target, id: tip.id });
				}
			}
			t.z = tip.z;
		}
		for (const [id, t] of this.#tips) {
			if (!seen.has(id) && now - t.time > LOST_MS) {
				events.push(...this.drop(id));
			}
		}
		return events;
	}

	/** Forget a fingertip, e.g. because its hand grips a knob. Returns its release, if it was pressing. */
	drop(id) {
		const t = this.#tips.get(id);
		this.#tips.delete(id);
		return t?.target ? [{ down: false, target: t.target, id }] : [];
	}

	reset() {
		return [...this.#tips.keys()].flatMap((id) => this.drop(id));
	}

	/** What the tracked fingertips are over: [{ target, pressed }]. */
	hovers() {
		return [...this.#tips.values()]
			.filter((t) => t.target || t.hover)
			.map((t) => ({ target: t.target ?? t.hover, pressed: t.target !== null, z: t.z }));
	}
}

/** Several fingers can press the same control. Passes on only the first press and the last release. */
export class PressCounter {
	#count = new Map();

	filter(events) {
		return events.filter(({ down, target }) => {
			const before = this.#count.get(target.key) ?? 0;
			const after = Math.max(0, before + (down ? 1 : -1));
			if (after) {
				this.#count.set(target.key, after);
			} else {
				this.#count.delete(target.key);
			}
			return (before === 0) !== (after === 0);
		});
	}
}
