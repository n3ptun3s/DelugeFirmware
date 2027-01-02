#!/usr/bin/env node
// SPDX-License-Identifier: GPL-3.0-or-later
// Serves the page and connects it to the emulator. It listens on this computer only; the headset reaches it
// over USB with "adb reverse".
import { createReadStream, realpathSync } from "node:fs";
import { stat } from "node:fs/promises";
import http from "node:http";
import path from "node:path";
import { fileURLToPath } from "node:url";
import { parseArgs } from "node:util";
import { WebSocketServer } from "ws";
import { parseInput } from "../shared/protocol.js";
import { Delugemu } from "./delugemu.js";
import { Mock } from "./mock.js";

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), "..");
// URL prefix -> folder. Nothing outside of these is served.
const MOUNTS = [
	["/three/", path.join(ROOT, "node_modules/three/build")],
	["/three-addons/", path.join(ROOT, "node_modules/three/examples/jsm")],
	["/shared/", path.join(ROOT, "shared")],
	["/", path.join(ROOT, "web")],
];
const MIME = {
	".html": "text/html; charset=utf-8",
	".js": "text/javascript; charset=utf-8",
	".webp": "image/webp",
	".glb": "model/gltf-binary",
};

/** Refuse other names, so a website cannot reach the bridge through a DNS name that points at this computer. */
function localHost(host = "") {
	return /^(localhost|127\.0\.0\.1)(:\d+)?$/.test(host);
}

async function serve(req, res) {
	const fail = (code) => res.writeHead(code).end(http.STATUS_CODES[code]);
	if (!localHost(req.headers.host)) {
		return fail(403);
	}
	if (req.method !== "GET" && req.method !== "HEAD") {
		return fail(405);
	}
	let url;
	try {
		url = decodeURIComponent(new URL(req.url, "http://localhost").pathname);
	} catch {
		return fail(400);
	}
	if (url === "/") {
		url = "/index.html";
	}
	const [prefix, dir] = MOUNTS.find(([p]) => url.startsWith(p));
	const file = path.resolve(dir, url.slice(prefix.length));
	const type = MIME[path.extname(file)];
	if (!file.startsWith(dir + path.sep) || !type || !(await stat(file).catch(() => null))?.isFile()) {
		return fail(404);
	}
	res.writeHead(200, { "Content-Type": type, "Cache-Control": "no-cache" });
	if (req.method === "HEAD") {
		return res.end();
	}
	createReadStream(file).on("error", () => res.destroy()).pipe(res);
}

/** Start the bridge. Resolves to { port, close } once it listens. */
export function startBridge({ backend, port = 8080, hz = 30, log = console.log }) {
	const server = http.createServer((req, res) => serve(req, res).catch(() => res.destroy()));
	const wss = new WebSocketServer({
		server,
		path: "/ws",
		maxPayload: 1024,
		verifyClient: ({ origin, req }) => localHost(req.headers.host) && origin === `http://${req.headers.host}`,
	});

	// Which clients hold which control. The emulator sees one press however many hold it, and everything a
	// client held is released when it goes away, so no note is left hanging.
	const held = new Map();
	const input = (ws, m) => {
		if (m.t === "enc") {
			return backend.send(m);
		}
		const key = m.t === "pad" ? `pad ${m.x} ${m.y}` : `button ${m.col} ${m.row}`;
		const holders = held.get(key)?.holders;
		if (m.d) {
			if (holders) {
				holders.add(ws);
			} else {
				held.set(key, { m, holders: new Set([ws]) });
				backend.send(m);
			}
		} else if (holders?.delete(ws) && holders.size === 0) {
			held.delete(key);
			backend.send(m);
		}
	};
	const releaseAll = (ws) => {
		for (const { m, holders } of [...held.values()]) {
			if (holders.has(ws)) {
				input(ws, { ...m, d: false });
			}
		}
	};

	let state = {};
	const broadcast = (msg) => {
		const text = JSON.stringify(msg);
		for (const ws of wss.clients) {
			// Skip a client that is too slow instead of queueing old frames. It gets a full state once it caught up.
			if (ws.bufferedAmount > 65536 && msg.t === "state") {
				ws.stale = true;
			} else if (ws.stale && msg.t === "state") {
				ws.stale = false;
				ws.send(JSON.stringify({ t: "state", ...state }));
			} else {
				ws.send(text);
			}
		}
	};

	backend.onConnection = (connected) => {
		held.clear();
		state = {};
		broadcast({ t: "status", connected });
	};

	wss.on("connection", (ws) => {
		ws.alive = true;
		ws.on("pong", () => (ws.alive = true));
		ws.on("error", () => {});
		ws.on("close", () => releaseAll(ws));
		ws.on("message", (data) => {
			const m = parseInput(data.toString());
			if (m) {
				input(ws, m);
			}
		});
		ws.send(JSON.stringify({ t: "status", connected: backend.connected }));
		if (Object.keys(state).length) {
			ws.send(JSON.stringify({ t: "state", ...state }));
		}
	});

	// A pulled USB cable does not close the connection by itself.
	const heartbeat = setInterval(() => {
		for (const ws of wss.clients) {
			if (!ws.alive) {
				ws.terminate();
			} else {
				ws.alive = false;
				ws.ping();
			}
		}
	}, 2000);

	let closing = false;
	const poll = async () => {
		while (!closing) {
			const t0 = performance.now();
			if (backend.connected && wss.clients.size) {
				try {
					const now = await backend.read();
					const diff = Object.fromEntries(Object.entries(now).filter(([k, v]) => v !== state[k]));
					if (Object.keys(diff).length) {
						state = now;
						broadcast({ t: "state", ...diff });
					}
				} catch {
					// The backend reports a lost connection itself.
				}
			}
			await new Promise((r) => setTimeout(r, Math.max(1, 1000 / hz - (performance.now() - t0))));
		}
	};

	return new Promise((resolve, reject) => {
		server.once("error", reject);
		server.listen(port, "127.0.0.1", () => {
			backend.start();
			poll();
			resolve({
				port: server.address().port,
				close() {
					closing = true;
					clearInterval(heartbeat);
					wss.clients.forEach((ws) => ws.terminate());
					backend.stop();
					server.close();
				},
			});
		});
		wss.on("error", () => {});
		log(backend instanceof Mock ? "Testmodus ohne Emulator" : "Bridge startet");
	});
}

if (process.argv[1] && realpathSync(process.argv[1]) === fileURLToPath(import.meta.url)) {
	const { values } = parseArgs({
		options: {
			mock: { type: "boolean", default: false },
			port: { type: "string", default: "8080" },
			hz: { type: "string", default: "30" },
			qmp: { type: "string", default: "/tmp/dz_qmp.sock" },
		},
	});
	const hz = Number(values.hz);
	if (!(hz >= 1 && hz <= 120)) {
		console.error("--hz muss zwischen 1 und 120 liegen");
		process.exit(1);
	}
	try {
		const { port } = await startBridge({
			backend: values.mock ? new Mock() : new Delugemu(values.qmp),
			port: Number(values.port),
			hz,
		});
		console.log(`http://localhost:${port}`);
	} catch (e) {
		console.error(e.code === "EADDRINUSE" ? `Port ${values.port} ist belegt, nimm --port` : e.message);
		process.exit(1);
	}
}
