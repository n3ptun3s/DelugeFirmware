// SPDX-License-Identifier: GPL-3.0-or-later
// Reads hands and controllers from WebXR, and draws them: the opaque panel covers the real hands in the
// passthrough image, so without this you could not see your fingers over it.
//
// The hand models (assets/hand-*.glb) are rigged with one bone per WebXR joint. Every bone follows its joint
// directly, so the drawn hand has the size and pose of the real one. Presses never use the model, only the joints.
import * as THREE from "three";
import { GLTFLoader } from "three/addons/loaders/GLTFLoader.js";

const TIPS = { thumb: "thumb-tip", index: "index-finger-tip", middle: "middle-finger-tip", ring: "ring-finger-tip", pinky: "pinky-finger-tip" };
const INDEX_TIP = TIPS.index;
const STICK = 0.05;

/** Matte glove: see-through where you look straight at it, solid towards the outline. The index tip, which plays, glows,
 * and the arm fades out behind the wrist. */
function gloveMaterial() {
	const m = new THREE.MeshLambertMaterial({ color: 0x5b6f86, transparent: true });
	m.onBeforeCompile = (shader) => {
		shader.vertexShader = shader.vertexShader
			.replace("#include <common>", "#include <common>\nattribute vec2 zone;\nvarying vec2 vZone;")
			.replace("#include <begin_vertex>", "#include <begin_vertex>\nvZone = zone;");
		shader.fragmentShader = shader.fragmentShader
			.replace("#include <common>", "#include <common>\nvarying vec2 vZone;")
			.replace(
				"#include <opaque_fragment>",
				`float rim = pow(1.0 - abs(dot(normal, normalize(vViewPosition))), 2.0);
				outgoingLight = mix(outgoingLight, vec3(0.62, 0.78, 0.95), rim * 0.7);
				outgoingLight = mix(outgoingLight, vec3(1.0, 0.55, 0.05), vZone.x * 0.8);
				diffuseColor.a = mix(0.5, 0.95, max(rim, vZone.x)) * vZone.y;
				#include <opaque_fragment>`,
			);
	};
	return m;
}

/** A skinned mesh whose bones are laid out flat, so that each can be set to a world pose. */
class HandModel extends THREE.Group {
	constructor(gltf) {
		super();
		let source;
		gltf.scene.updateMatrixWorld(true);
		gltf.scene.traverse((o) => o.isSkinnedMesh && (source = o));
		const { skeleton, geometry } = source;
		const tipBone = skeleton.bones.findIndex((b) => b.name === INDEX_TIP);
		if (tipBone < 0) {
			throw new Error("hand model without WebXR joint names");
		}

		// Per vertex, in the model's own pose: x = how close to the index fingertip, y = 0 behind the wrist, 1 from the palm on.
		const tip = new THREE.Vector3().setFromMatrixPosition(skeleton.boneInverses[tipBone].clone().invert());
		const toWrist = skeleton.boneInverses[skeleton.bones.findIndex((b) => b.name === "wrist")];
		const pos = geometry.attributes.position;
		const zone = new Float32Array(pos.count * 2);
		const v = new THREE.Vector3();
		for (let i = 0; i < pos.count; i++) {
			zone[i * 2] = 1 - THREE.MathUtils.smoothstep(v.fromBufferAttribute(pos, i).distanceTo(tip), 0.004, 0.014);
			// The fingers point along the wrist's -z.
			zone[i * 2 + 1] = 1 - THREE.MathUtils.smoothstep(v.applyMatrix4(toWrist).z, -0.045, 0.01);
		}
		geometry.setAttribute("zone", new THREE.BufferAttribute(zone, 2));

		this.bones = new Map();
		for (const bone of skeleton.bones) {
			bone.removeFromParent();
			bone.scale.setScalar(1);
			this.bones.set(bone.name, bone);
		}
		this.add(...skeleton.bones);
		// First only the depth, then the colour: of a see-through hand just the front shows, not every layer inside.
		const depth = new THREE.SkinnedMesh(geometry, new THREE.MeshBasicMaterial({ colorWrite: false }));
		const glove = new THREE.SkinnedMesh(geometry, gloveMaterial());
		[depth, glove].forEach((mesh, i) => {
			mesh.bind(skeleton, new THREE.Matrix4());
			mesh.frustumCulled = false;
			mesh.renderOrder = 2 + i;
			this.add(mesh);
		});
		depth.material.transparent = true; // drawn in the same pass as the glove, after the panel
		this.visible = false;
	}

	pose(joints) {
		for (const [name, bone] of this.bones) {
			const j = joints[name];
			if (j) {
				bone.position.copy(j);
				bone.quaternion.copy(j.orientation);
			}
		}
	}
}

export class Hands extends THREE.Group {
	models = {};
	#matrix = new THREE.Matrix4();

	constructor() {
		super();
		this.dots = new THREE.InstancedMesh(new THREE.SphereGeometry(0.005, 12, 8), new THREE.MeshLambertMaterial({ color: 0xffa020 }), 10);
		this.dots.frustumCulled = false;
		this.dots.count = 0;
		this.sticks = Object.fromEntries(["left", "right", "none"].map((side) => {
			const stick = new THREE.Group();
			const shaft = new THREE.Mesh(new THREE.CylinderGeometry(0.0016, 0.0032, STICK, 12), new THREE.MeshLambertMaterial({ color: 0xd8d4ca }));
			shaft.rotation.x = -Math.PI / 2;
			shaft.position.z = -STICK / 2;
			const end = new THREE.Mesh(new THREE.SphereGeometry(0.0035, 12, 8), new THREE.MeshLambertMaterial({ color: 0xffa020 }));
			end.position.z = -STICK;
			stick.add(shaft, end);
			stick.visible = false;
			this.add(stick);
			return [side, stick];
		}));
		this.add(this.dots);
	}

	/**
	 * Returns { hands, controllers } with world positions:
	 * hands: [{ id, tips: { thumb, index, middle, ring, pinky } }], controllers: [{ id, tip, gamepad }]
	 */
	read(frame, space, sources) {
		const hands = [];
		const controllers = [];
		let dots = 0;
		for (const shown of [...Object.values(this.models), ...Object.values(this.sticks)]) {
			shown.visible = false;
		}
		for (const source of sources) {
			if (source.hand) {
				const joints = {};
				for (const [name, joint] of source.hand) {
					const p = frame.getJointPose(joint, space);
					if (p) {
						const { x, y, z } = p.transform.position;
						joints[name] = { x, y, z, orientation: p.transform.orientation };
					}
				}
				if (!Object.values(TIPS).every((t) => joints[t])) {
					continue;
				}
				hands.push({ id: source.handedness, tips: Object.fromEntries(Object.entries(TIPS).map(([k, t]) => [k, joints[t]])) });
				const model = this.models[source.handedness];
				if (model) {
					model.visible = true;
					model.pose(joints);
				} else {
					for (const tip of Object.values(TIPS)) {
						const p = joints[tip];
						this.dots.setMatrixAt(dots++, this.#matrix.makeTranslation(p.x, p.y, p.z));
					}
				}
			} else if (source.targetRaySpace && source.targetRayMode === "tracked-pointer") {
				const p = frame.getPose(source.targetRaySpace, space);
				if (p) {
					// A drumstick tip a little in front of the controller.
					const stick = this.sticks[source.handedness];
					stick.visible = true;
					stick.position.copy(p.transform.position);
					stick.quaternion.copy(p.transform.orientation);
					const tip = new THREE.Vector3(0, 0, -STICK).applyQuaternion(stick.quaternion).add(stick.position);
					controllers.push({ id: source.handedness, tip, gamepad: source.gamepad });
				}
			}
		}
		this.dots.count = dots;
		this.dots.instanceMatrix.needsUpdate = true;
		return { hands, controllers };
	}
}

/** Load both hand models into `hands`. Until they are there, it shows dots. */
export async function loadHands(hands) {
	const loader = new GLTFLoader();
	await Promise.all(["left", "right"].map(async (side) => {
		const model = new HandModel(await loader.loadAsync(`/assets/hand-${side}.glb`));
		hands.models[side] = model;
		hands.add(model);
	}));
}
