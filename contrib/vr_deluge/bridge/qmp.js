// SPDX-License-Identifier: GPL-3.0-or-later
// Small QMP (QEMU Machine Protocol) client. Replies come in the order of the commands, so commands are
// written right away and matched to their replies first in, first out.
import net from "node:net";

export class QmpClient {
	#socket;
	#waiting = [];
	#buffer = "";
	closed = false;

	static connect(path, onClose) {
		return new Promise((resolve, reject) => {
			const client = new QmpClient();
			const socket = net.createConnection(path);
			client.#socket = socket;
			socket.setEncoding("utf8");
			let greeted = false;
			// QEMU serves one QMP client at a time. A second one connects but never gets a greeting.
			const timer = setTimeout(() => socket.destroy(new Error("no QMP greeting (is another client attached?)")), 3000);
			socket.on("data", (chunk) => {
				client.#buffer += chunk;
				let end;
				while ((end = client.#buffer.indexOf("\n")) >= 0) {
					const line = client.#buffer.slice(0, end).trim();
					client.#buffer = client.#buffer.slice(end + 1);
					if (!line) {
						continue;
					}
					const msg = JSON.parse(line);
					if (!greeted) {
						greeted = true;
						clearTimeout(timer);
						client.execute("qmp_capabilities").then(() => resolve(client), reject);
					} else if (!("event" in msg)) {
						const w = client.#waiting.shift();
						if (msg.error) {
							w?.reject(new Error(msg.error.desc));
						} else {
							w?.resolve(msg.return);
						}
					}
				}
			});
			socket.on("error", reject);
			socket.on("close", () => {
				clearTimeout(timer);
				client.closed = true;
				const err = new Error("QMP connection closed");
				reject(err);
				client.#waiting.splice(0).forEach((w) => w.reject(err));
				onClose?.();
			});
		});
	}

	execute(command, args) {
		if (this.closed) {
			return Promise.reject(new Error("QMP connection closed"));
		}
		return new Promise((resolve, reject) => {
			this.#waiting.push({ resolve, reject });
			this.#socket.write(JSON.stringify(args ? { execute: command, arguments: args } : { execute: command }) + "\n");
		});
	}

	get(path, property) {
		return this.execute("qom-get", { path, property });
	}

	set(path, property, value) {
		return this.execute("qom-set", { path, property, value });
	}

	/** Find devices by QOM type, breadth first. Returns { type: path }, or throws if one is missing. */
	async findDevices(types, root = "/machine") {
		const found = {};
		const queue = [root];
		for (let n = 0; queue.length && n < 4096; n++) {
			const path = queue.shift();
			for (const e of await this.execute("qom-list", { path }).catch(() => [])) {
				if (!e.type.startsWith("child<")) {
					continue;
				}
				const child = `${path}/${e.name}`;
				const type = e.type.slice(6, -1);
				if (types.includes(type)) {
					found[type] ??= child;
				}
				queue.push(child);
			}
			if (types.every((t) => found[t])) {
				return found;
			}
		}
		throw new Error(`not a Deluge emulator: missing ${types.filter((t) => !found[t]).join(", ")}`);
	}

	close() {
		this.#socket.destroy();
	}
}
