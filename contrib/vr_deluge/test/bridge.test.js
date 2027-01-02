import assert from "node:assert/strict";
import { once } from "node:events";
import { existsSync } from "node:fs";
import http from "node:http";
import { after, before, test } from "node:test";
import { WebSocket } from "ws";
import { Delugemu } from "../bridge/delugemu.js";
import { Mock } from "../bridge/mock.js";
import { startBridge } from "../bridge/server.js";
import { bytesFromBase64, decodeOled, ledIndex, padOffset } from "../shared/protocol.js";

const quiet = () => {};

/** A page: keeps the merged state and waits for a condition on it. */
async function connect(port, origin = `http://localhost:${port}`) {
	const ws = new WebSocket(`ws://localhost:${port}/ws`, { origin });
	const page = { ws, state: {}, connected: null, send: (m) => ws.send(JSON.stringify(m)) };
	ws.on("message", (d) => {
		const { t, ...rest } = JSON.parse(d);
		t === "state" ? Object.assign(page.state, rest) : (page.connected = rest.connected);
	});
	page.until = async (check, ms = 3000) => {
		for (const end = Date.now() + ms; !check(page); ) {
			assert.ok(Date.now() < end, `timeout: ${check}`);
			await new Promise((r) => setTimeout(r, 10));
		}
	};
	await once(ws, "open");
	return page;
}

const backend = new Mock();
let bridge;
before(async () => (bridge = await startBridge({ backend, port: 0, log: quiet })));
after(() => bridge.close());

const get = (path, headers = {}) =>
	new Promise((resolve, reject) => {
		http.get({ host: "127.0.0.1", port: bridge.port, path, headers: { host: `localhost:${bridge.port}`, ...headers } }, (r) => {
			r.resume();
			resolve(r.statusCode);
		}).on("error", reject);
	});

test("serves the page and nothing else", async () => {
	assert.equal(await get("/"), 200);
	assert.equal(await get("/three/three.module.js"), 200);
	assert.equal(await get("/shared/layout.js"), 200);
	assert.equal(await get("/three-addons/loaders/GLTFLoader.js"), 200);
	assert.equal(await get("/assets/deluge.glb"), 200);
	for (const path of ["/../package.json", "/%2e%2e/package.json", "/shared/..%2fbridge/server.js", "/nope.js", "/assets", "/%"]) {
		assert.notEqual(await get(path), 200, path);
	}
	assert.equal(await get("/", { host: "evil.example" }), 403);
});

test("refuses other websites", async () => {
	const ws = new WebSocket(`ws://localhost:${bridge.port}/ws`, { origin: "http://evil.example" });
	const [err] = await once(ws, "error");
	assert.match(err.message, /401/);
});

test("passes input on and sends the changed state back", async () => {
	const page = await connect(bridge.port);
	await page.until((p) => p.connected && p.state.pads);
	page.ws.send("rubbish");
	page.send({ t: "pad", x: 99, y: 0, d: true });
	page.send({ t: "pad", x: 2, y: 3, d: true });
	page.send({ t: "button", col: 8, row: 3, d: true });
	await page.until((p) => p.state.leds[ledIndex(8, 3)] === "1" && bytesFromBase64(p.state.pads)[padOffset(2, 3) + 2] === 128);
	assert.deepEqual(backend.events.splice(0).map((e) => e.t), ["pad", "button"]);

	// A second page gets the whole state, and shares the press.
	const other = await connect(bridge.port);
	await other.until((p) => p.state.leds?.[ledIndex(8, 3)] === "1");
	other.send({ t: "pad", x: 2, y: 3, d: true });
	other.send({ t: "enc", i: 3, n: -2 });
	await page.until(() => backend.events.length);
	page.ws.close();
	await other.until(() => backend.events.length === 2);
	assert.deepEqual(backend.events.splice(0), [{ t: "enc", i: 3, n: -2 }, { t: "button", col: 8, row: 3, d: false }]);
	other.ws.terminate();
	await page.until(() => backend.events.length);
	assert.deepEqual(backend.events.splice(0), [{ t: "pad", x: 2, y: 3, d: false }]);
});

// Set DELUGEMU_QMP to the socket of a running emulator to test against the real firmware.
const qmp = process.env.DELUGEMU_QMP;
test("drives the real emulator", { skip: !qmp && "DELUGEMU_QMP not set" }, async () => {
	assert.ok(existsSync(qmp));
	const real = await startBridge({ backend: new Delugemu(qmp, quiet), port: 0, log: quiet });
	try {
		const page = await connect(real.port);
		await page.until((p) => p.state.oled, 8000);
		const shown = () => decodeOled(bytesFromBase64(page.state.oled), page.state.page).reduce((a, b) => a + b);
		assert.ok(shown() > 50, "the display shows something");
		const led = (p) => p.state.leds[ledIndex(8, 3)];
		const was = led(page);
		const tap = async (m) => {
			page.send({ ...m, d: true });
			await new Promise((r) => setTimeout(r, 80));
			page.send({ ...m, d: false });
		};
		await tap({ t: "button", col: 8, row: 3 });
		await page.until((p) => led(p) !== was);
		await tap({ t: "button", col: 8, row: 3 });
		await page.until((p) => led(p) === was);
		const pads = page.state.pads;
		await tap({ t: "pad", x: 4, y: 4 });
		await page.until((p) => p.state.pads !== pads);
		await tap({ t: "pad", x: 4, y: 4 });
		const oled = page.state.oled;
		page.send({ t: "enc", i: 2, n: 3 }); // tempo, shown in a popup
		await page.until((p) => p.state.oled !== oled);
		page.send({ t: "enc", i: 2, n: -3 });
		await new Promise((r) => setTimeout(r, 100));
		page.ws.terminate();
	} finally {
		real.close();
	}
});
