// SPDX-License-Identifier: GPL-3.0-or-later
// Reads hands and controllers from WebXR, and draws them: the opaque panel covers the real hands in the
// passthrough image, so without this you could not see your fingers over it.
import * as THREE from "three";

const FINGERS = ["thumb", "index-finger", "middle-finger", "ring-finger", "pinky-finger"];
const TIPS = { thumb: "thumb-tip", index: "index-finger-tip", middle: "middle-finger-tip", ring: "ring-finger-tip", pinky: "pinky-finger-tip" };
const joints = (f) => ["metacarpal", "phalanx-proximal", "phalanx-intermediate", "phalanx-distal", "tip"]
	.filter((j) => f !== "thumb" || j !== "phalanx-intermediate")
	.map((j) => `${f}-${j}`);
const BONES = FINGERS.flatMap((f) => ["wrist", ...joints(f)].slice(0, -1).map((a, i) => [a, joints(f)[i]]));
const STEPS = 4; // balls per bone
const THICK = 0.5; // thinner than the real hand, to hide less of the panel
const MAX = 2 * (BONES.length * STEPS + 5);

export class Hands extends THREE.Group {
	#matrix = new THREE.Matrix4();

	constructor() {
		super();
		this.balls = new THREE.InstancedMesh(
			new THREE.SphereGeometry(1, 10, 8),
			new THREE.MeshLambertMaterial({ color: 0x9fc4ff }),
			MAX,
		);
		this.balls.frustumCulled = false;
		this.balls.count = 0;
		this.add(this.balls);
	}

	/**
	 * Returns { hands, controllers } with world positions:
	 * hands: [{ id, tips: { thumb, index, middle, ring, pinky } }], controllers: [{ id, tip, gamepad }]
	 */
	read(frame, space, sources) {
		const hands = [];
		const controllers = [];
		let n = 0;
		const ball = (x, y, z, r) => {
			if (n < MAX) {
				this.balls.setMatrixAt(n++, this.#matrix.makeScale(r, r, r).setPosition(x, y, z));
			}
		};
		for (const source of sources) {
			if (source.hand) {
				const pose = {};
				for (const [name, joint] of source.hand) {
					const p = frame.getJointPose(joint, space);
					if (p) {
						const { x, y, z } = p.transform.position;
						pose[name] = { x, y, z, r: p.radius || 0.008 };
					}
				}
				if (!Object.values(TIPS).every((t) => pose[t])) {
					continue;
				}
				hands.push({ id: source.handedness, tips: Object.fromEntries(Object.entries(TIPS).map(([k, t]) => [k, pose[t]])) });
				for (const [a, b] of BONES) {
					const p = pose[a];
					const q = pose[b];
					// Leave out the wrist end: its balls would only hide the panel.
					for (let i = a === "wrist" ? STEPS : 0; i < STEPS && p && q; i++) {
						const t = i / STEPS;
						ball(p.x + (q.x - p.x) * t, p.y + (q.y - p.y) * t, p.z + (q.z - p.z) * t, (p.r + (q.r - p.r) * t) * THICK);
					}
				}
				for (const tip of Object.values(TIPS)) {
					const p = pose[tip];
					ball(p.x, p.y, p.z, p.r * THICK);
				}
			} else if (source.targetRaySpace && source.targetRayMode === "tracked-pointer") {
				const p = frame.getPose(source.targetRaySpace, space);
				if (p) {
					// A drumstick tip a little in front of the controller.
					const tip = new THREE.Vector3(0, 0, -0.05).applyMatrix4(new THREE.Matrix4().fromArray(p.transform.matrix));
					controllers.push({ id: source.handedness, tip, gamepad: source.gamepad });
					for (let i = 0; i <= STEPS; i++) {
						const q = new THREE.Vector3(0, 0, -0.0125 * i).applyMatrix4(new THREE.Matrix4().fromArray(p.transform.matrix));
						ball(q.x, q.y, q.z, 0.004);
					}
				}
			}
		}
		this.balls.count = n;
		this.balls.instanceMatrix.needsUpdate = true;
		return { hands, controllers };
	}
}
