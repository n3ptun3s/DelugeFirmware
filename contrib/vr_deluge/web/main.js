// SPDX-License-Identifier: GPL-3.0-or-later
import * as THREE from "three";
import { ENCODERS, ENCODER_R, PANEL_H, PANEL_W, hitTest } from "../shared/layout.js";
import { CORNERS, CornerCapture, solve } from "./calibration.js";
import { GripTracker } from "./encoder.js";
import { Hands, loadHands } from "./hands.js";
import { Link } from "./link.js";
import { Label, Menu } from "./menu.js";
import { KNOB_H, Panel, loadModel } from "./panel.js";
import { PressCounter, TouchTracker } from "./touch.js";

// Tuning without code: ?press=4&release=10&knob=14 (millimetres)
const params = new URLSearchParams(location.search);
const mm = (name, fallback) => (Number(params.get(name)) || fallback) / 1000;
const knobTop = mm("knob", KNOB_H * 1000);

const STATUS = {
	offline: "Keine Verbindung zur Bridge",
	waiting: "Bridge läuft, warte auf den Emulator",
	ready: "Verbunden",
};
const $ = (id) => document.getElementById(id);

// ---- Scene ---------------------------------------------------------------------------------------------------

const renderer = new THREE.WebGLRenderer({ antialias: true, alpha: true });
renderer.setPixelRatio(Math.min(devicePixelRatio, 2));
renderer.xr.enabled = true;
renderer.xr.setReferenceSpaceType("local-floor");
document.body.prepend(renderer.domElement);

const scene = new THREE.Scene();
const camera = new THREE.PerspectiveCamera(8, 1, 0.01, 20);
// `stage` carries the pose and size of the virtual device, everything on it is in panel space.
const stage = new THREE.Group();
const panel = new Panel(await loadModel());
const menu = new Menu();
menu.position.set(0, PANEL_H / 2 + 0.03, 0.05);
menu.rotation.x = THREE.MathUtils.degToRad(60);
menu.visible = false;
stage.add(panel, menu);
const hands = new Hands();
loadHands(hands).catch((e) => console.warn("hands:", e)); // until then, and without them, dots mark the fingertips
hands.visible = false;
const label = new Label();
scene.add(stage, hands, label, new THREE.HemisphereLight(0xffffff, 0x556070, 2.2));

// ---- Input to the emulator -------------------------------------------------------------------------------------

const link = new Link({
	onState: (state, changed) => panel.show(state, changed),
	onStatus: (s) => ($("status").textContent = `${STATUS[s]}. Maus: klicken, am Encoder scrollen, Rechtsklick hält gedrückt.`),
});
const presses = new PressCounter();
const pressTargets = (events) => presses.filter(events).forEach((e) => link.press(e.target, e.down));
const turn = (encoder, n) => {
	link.turn(encoder, n);
	panel.turn(encoder, n);
};

const touch = new TouchTracker({
	hitTest,
	top: (t) => (t.kind === "encoder" ? knobTop : 0),
	press: mm("press", 4),
	release: mm("release", 10),
});
const menuTouch = new TouchTracker({ hitTest: menu.hitTest, press: 0.004, release: 0.012 });
const grips = new GripTracker({ encoders: ENCODERS, radius: ENCODER_R, height: knobTop });
const gripEvents = (events) => {
	for (const e of events) {
		if (e.type === "turn") {
			turn(e.encoder, e.n);
		} else {
			pressTargets([{ down: e.down, target: hitTest(e.encoder.x, e.encoder.y) }]);
		}
	}
};

// ---- Mouse and touch screen --------------------------------------------------------------------------------------

const el = renderer.domElement;
const ray = new THREE.Raycaster();
const plane = new THREE.Plane();
const pointers = new Map();
const latched = new Map();

function underPointer(ev) {
	const ndc = new THREE.Vector2((ev.clientX / el.clientWidth) * 2 - 1, 1 - (ev.clientY / el.clientHeight) * 2);
	ray.setFromCamera(ndc, camera);
	plane.setFromNormalAndCoplanarPoint(new THREE.Vector3(0, 0, 1).applyQuaternion(stage.quaternion), stage.position);
	const p = ray.ray.intersectPlane(plane, new THREE.Vector3());
	return p && hitTest(...stage.worldToLocal(p).toArray().slice(0, 2));
}

el.addEventListener("pointerdown", (ev) => {
	const target = underPointer(ev);
	if (!target) {
		return;
	}
	if (ev.button === 2) {
		// Latch, e.g. to hold SHIFT with only one pointer.
		const down = !latched.delete(target.key);
		if (down) {
			latched.set(target.key, target);
		}
		pressTargets([{ down, target }]);
	} else if (ev.button === 0) {
		el.setPointerCapture(ev.pointerId);
		pointers.set(ev.pointerId, target);
		pressTargets([{ down: true, target }]);
	}
});
const pointerUp = (ev) => {
	const target = pointers.get(ev.pointerId);
	if (target && pointers.delete(ev.pointerId)) {
		pressTargets([{ down: false, target }]);
	}
};
el.addEventListener("pointerup", pointerUp);
el.addEventListener("pointercancel", pointerUp);
el.addEventListener("contextmenu", (ev) => ev.preventDefault());
let wheel = 0;
el.addEventListener(
	"wheel",
	(ev) => {
		ev.preventDefault();
		const target = underPointer(ev);
		if (target?.kind !== "encoder") {
			wheel = 0;
			return;
		}
		// Trackpads send many small steps, mice one large one.
		wheel -= ev.deltaMode ? ev.deltaY * 30 : ev.deltaY;
		const n = Math.trunc(wheel / 60);
		wheel -= n * 60;
		if (n) {
			turn(target, Math.max(-3, Math.min(3, n)));
		}
	},
	{ passive: false },
);

/** Everything up: nothing may keep sounding when the input goes away. */
function releaseAll() {
	pressTargets(touch.reset());
	gripEvents(grips.reset());
	pressTargets([...pointers.values(), ...latched.values()].map((target) => ({ down: false, target })));
	pointers.clear();
	latched.clear();
	menuTouch.reset();
}
addEventListener("blur", releaseAll);

// ---- Placing the device --------------------------------------------------------------------------------------------

const ANCHOR_KEY = "vr-deluge-anchor";
// The other fingers of a pointing hand come close enough to the surface to set off pads by accident.
let allFingers = false;
let glass = false;
let notice = null; // { text, until }
let calibration = null; // { hand, capture }
let anchor = null;
let anchorWanted = 0; // when to anchor the current pose, 0 = not
let anchorRun = 0; // counts placements, so that a late answer for an old one is ignored
let placed = false;

const say = (text, now, ms = 6000) => (notice = { text, until: now + ms });

/** The pose was changed on purpose: drop the old anchor and set a new one once it has settled. */
function moved(now) {
	placed = true;
	anchorRun++;
	anchor?.delete();
	anchor = null;
	anchorWanted = now + 500;
}

function placeFree(head, now) {
	const forward = new THREE.Vector3(0, 0, -1).applyQuaternion(head.quaternion).setY(0);
	if (forward.lengthSq() < 0.01) {
		forward.set(0, 0, -1);
	}
	stage.position.copy(head.position).addScaledVector(forward.normalize(), 0.45);
	stage.position.y -= 0.45;
	stage.rotation.set(THREE.MathUtils.degToRad(-70), Math.atan2(-forward.x, -forward.z), 0, "YXZ");
	stage.scale.setScalar(1.5);
	panel.body.visible = true;
	moved(now);
}

function forgetAnchor(session) {
	const old = JSON.parse(localStorage.getItem(ANCHOR_KEY) ?? "null");
	localStorage.removeItem(ANCHOR_KEY);
	if (old) {
		session.deletePersistentAnchor?.(old.id).catch(() => {});
	}
}

async function setAnchor(frame, space) {
	const run = anchorRun;
	const place = { scale: stage.scale.x, onDevice: !panel.body.visible };
	try {
		const a = await frame.createAnchor(new XRRigidTransform(stage.position, stage.quaternion), space);
		if (run !== anchorRun) {
			a.delete();
			return;
		}
		anchor = a;
		forgetAnchor(frame.session);
		if (a.requestPersistentHandle) {
			const id = await a.requestPersistentHandle();
			if (run === anchorRun) {
				localStorage.setItem(ANCHOR_KEY, JSON.stringify({ id, ...place }));
			} else {
				frame.session.deletePersistentAnchor?.(id).catch(() => {});
			}
		}
	} catch (e) {
		// Without an anchor the device simply stays where it is in the room's coordinates.
		console.warn("anchor:", e);
	}
}

async function restoreAnchor(session) {
	const saved = JSON.parse(localStorage.getItem(ANCHOR_KEY) ?? "null");
	if (!saved || !session.restorePersistentAnchor) {
		return;
	}
	const run = anchorRun;
	try {
		const a = await session.restorePersistentAnchor(saved.id);
		// Only the automatic first placement may be replaced, which is run 1 at most.
		if (run === anchorRun || anchorRun === 1) {
			anchorRun++;
			anchorWanted = 0;
			placed = true;
			anchor?.delete();
			anchor = a;
			stage.scale.setScalar(saved.scale);
			panel.body.visible = !saved.onDevice;
		} else {
			a.delete();
		}
	} catch (e) {
		console.warn("restore anchor:", e);
	}
}

const NUDGES = {
	left: () => stage.translateX(-0.001),
	right: () => stage.translateX(0.001),
	away: () => stage.translateY(0.001),
	near: () => stage.translateY(-0.001),
	up: () => stage.translateZ(0.001),
	down: () => stage.translateZ(-0.001),
	ccw: () => stage.rotateZ(THREE.MathUtils.degToRad(0.25)),
	cw: () => stage.rotateZ(THREE.MathUtils.degToRad(-0.25)),
	smaller: () => stage.scale.multiplyScalar(0.995),
	bigger: () => stage.scale.multiplyScalar(1.005),
};
let menuHeld = null; // { key, next } for the repeating buttons

function menuAction(key, id, head, tips, now) {
	if (NUDGES[key]) {
		NUDGES[key]();
		moved(now);
		menuHeld = { key, id, next: now + 400 };
	} else if (key === "calibrate") {
		const hand = id.split(":")[0];
		releaseAll();
		calibration = { hand, capture: new CornerCapture(tips.get(`${hand}:index`), now) };
	} else if (key === "free") {
		placeFree(head, now);
	} else if (key === "fingers") {
		releaseAll();
		allFingers = !allFingers;
	} else if (key === "glass") {
		glass = !glass;
		panel.opacity = glass ? 0.45 : 1;
	} else if (key === "exit") {
		renderer.xr.getSession().end();
	}
}

function calibrate(tips, now) {
	const tip = tips.get(`${calibration.hand}:index`) ?? null;
	const { capture } = calibration;
	const r = capture.update(tip, now);
	if (r.timeout) {
		calibration = null;
		return say("Einmessen abgebrochen", now);
	}
	if (r.done) {
		calibration = null;
		const pose = solve(capture.points);
		if (pose.reason) {
			return say(`${pose.reason}. Bitte neu einmessen`, now, 10000);
		}
		stage.position.copy(pose.position);
		stage.quaternion.copy(pose.quaternion);
		stage.scale.setScalar(pose.scale);
		panel.body.visible = false; // the real one is there
		moved(now);
		return say(`Eingemessen, Abweichung ${Math.round(pose.error * 1000)} mm`, now);
	}
	const n = capture.points.length;
	label.draw(`${n + 1}/4  Eck-Pad ${CORNERS[n].label} halten`, r.progress);
	if (tip) {
		label.position.copy(tip);
		label.position.y += 0.09;
	}
}

// ---- Headset -----------------------------------------------------------------------------------------------------------

const stickTurn = new Map(); // controller -> time of its next detent

/** Left/right on the stick turns the knob that the controller's tip is at. */
function stick({ id, tip, gamepad }, now) {
	const x = gamepad?.axes[2] ?? 0;
	const p = stage.worldToLocal(tip.clone());
	const e = p.z < 0.05 && hitTest(p.x, p.y);
	if (Math.abs(x) < 0.5 || e?.kind !== "encoder") {
		stickTurn.delete(id);
	} else if (now >= (stickTurn.get(id) ?? 0)) {
		turn(e, Math.sign(x));
		stickTurn.set(id, now + (stickTurn.has(id) ? 90 : 300));
	}
}

function xrFrame(now, frame) {
	const space = renderer.xr.getReferenceSpace();
	const session = frame.session;
	const viewer = space && frame.getViewerPose(space);
	if (!viewer) {
		return;
	}
	const head = {
		position: new THREE.Vector3().copy(viewer.transform.position),
		quaternion: new THREE.Quaternion().copy(viewer.transform.orientation),
	};
	if (!placed) {
		placeFree(head, now);
		// Leave a saved place alone until the player moves the device.
		anchorWanted = 0;
	}
	if (anchorWanted && now >= anchorWanted && frame.createAnchor) {
		anchorWanted = 0;
		setAnchor(frame, space);
	}
	const anchorPose = anchor && frame.getPose(anchor.anchorSpace, space);
	if (anchorPose) {
		stage.position.copy(anchorPose.transform.position);
		stage.quaternion.copy(anchorPose.transform.orientation);
	}
	stage.updateMatrixWorld(true);

	const input = hands.read(frame, space, session.inputSources);
	const tips = new Map(); // "right:index" -> world position
	for (const h of input.hands) {
		for (const [finger, p] of Object.entries(h.tips)) {
			tips.set(`${h.id}:${finger}`, p);
		}
	}
	for (const c of input.controllers) {
		tips.set(`${c.id}:index`, c.tip);
	}
	const inSpace = (group, id) => {
		const p = group.worldToLocal(new THREE.Vector3().copy(tips.get(id)));
		return { id, x: p.x, y: p.y, z: p.z };
	};

	if (calibration) {
		calibrate(tips, now);
	} else {
		gripEvents(
			grips.update(
				input.hands.map((h) => ({
					id: h.id,
					thumb: inSpace(stage, `${h.id}:thumb`),
					index: inSpace(stage, `${h.id}:index`),
					middle: inSpace(stage, `${h.id}:middle`),
				})),
				now,
			),
		);
		const playing = [];
		for (const id of tips.keys()) {
			if (grips.isGripping(id.split(":")[0])) {
				pressTargets(touch.drop(id));
			} else if (allFingers || id.endsWith(":index")) {
				playing.push(inSpace(stage, id));
			}
		}
		pressTargets(touch.update(playing, now));
		input.controllers.forEach((c) => stick(c, now));

		const pokes = [...tips.keys()].filter((id) => id.endsWith(":index")).map((id) => inSpace(menu, id));
		for (const e of menuTouch.update(pokes, now)) {
			if (e.down) {
				menuAction(e.target.key, e.id, head, tips, now);
			} else if (menuHeld?.id === e.id) {
				menuHeld = null;
			}
			if (calibration) {
				break;
			}
		}
		if (menuHeld && now >= menuHeld.next) {
			NUDGES[menuHeld.key]();
			moved(now);
			menuHeld.next = now + 80;
		}
	}

	// While calibrating you need to see the real device.
	stage.visible = !calibration;
	label.visible = !!calibration && tips.has(`${calibration?.hand}:index`);
	if (notice && now > notice.until) {
		notice = null;
	}
	menu.draw({
		text: notice?.text ?? STATUS[link.status],
		pressed: menuTouch.hovers().find((h) => h.pressed)?.target.key ?? null,
		allFingers,
		glass,
	});
	panel.showTouches(touch.hovers());
}

async function enter() {
	const mode = (await navigator.xr.isSessionSupported("immersive-ar").catch(() => false)) ? "immersive-ar" : "immersive-vr";
	let session;
	try {
		session = await navigator.xr.requestSession(mode, {
			requiredFeatures: ["local-floor"],
			optionalFeatures: ["hand-tracking", "anchors"],
		});
	} catch (e) {
		$("status").textContent = `Brille lässt sich nicht starten: ${e.message}`;
		return;
	}
	releaseAll();
	scene.background = mode === "immersive-ar" ? null : new THREE.Color(0x17181b);
	placed = false;
	anchor = null;
	anchorRun = 0;
	anchorWanted = 0;
	calibration = null;
	menuHeld = null;
	session.addEventListener("visibilitychange", () => session.visibilityState !== "visible" && releaseAll());
	session.addEventListener("end", () => {
		releaseAll();
		anchor = null;
		menu.visible = hands.visible = label.visible = false;
		stage.visible = true;
		panel.showTouches([]);
		scene.background = null;
		desktopView();
	});
	await renderer.xr.setSession(session);
	menu.visible = hands.visible = true;
	restoreAnchor(session);
}

/** Without a headset: the panel straight from above, filling the window. */
function desktopView() {
	if (renderer.xr.isPresenting) {
		return;
	}
	stage.position.set(0, 0, 0);
	stage.quaternion.identity();
	stage.scale.setScalar(1);
	panel.body.visible = true;
	const h = innerHeight - $("bar").offsetHeight;
	camera.aspect = innerWidth / h;
	const t = Math.tan(THREE.MathUtils.degToRad(camera.fov / 2));
	camera.position.set(0, 0, Math.max(PANEL_H, PANEL_W / camera.aspect) * (1.04 / (2 * t)));
	camera.rotation.set(0, 0, 0);
	camera.updateProjectionMatrix();
	renderer.setSize(innerWidth, h);
}
addEventListener("resize", desktopView);
// three.js ends the session after our own handler, so lay the view out again then.
renderer.xr.addEventListener("sessionend", desktopView);
desktopView();

renderer.setAnimationLoop((now, frame) => {
	if (frame && renderer.xr.isPresenting) {
		xrFrame(now, frame);
	}
	renderer.render(scene, camera);
});

$("enter").addEventListener("click", enter);
if (navigator.xr) {
	const modes = ["immersive-ar", "immersive-vr"].map((m) => navigator.xr.isSessionSupported(m).catch(() => false));
	$("enter").hidden = !(await Promise.all(modes)).some(Boolean);
}
// For tests.
window.vrDeluge = { renderer, stage, link, menu, panel, get calibrating() { return calibration; } };
