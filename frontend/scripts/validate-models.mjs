#!/usr/bin/env node
/**
 * Validates every mod model with the same limits the server enforces.
 *
 * The server probe reads the container envelope; this script parses the glTF
 * with @gltf-transform/core so a structurally broken document fails at build
 * time instead of at spawn. A `.gltf` must embed every buffer and image as a
 * data: URI: the asset route serves one file by content hash, so a sibling
 * `.bin` or texture can never resolve.
 */

import { readFileSync, readdirSync } from "node:fs";
import { dirname, join, relative, resolve } from "node:path";
import { fileURLToPath } from "node:url";
import { NodeIO } from "@gltf-transform/core";

const ROOT = resolve(dirname(fileURLToPath(import.meta.url)), "../..");
const MODS = join(ROOT, "mods");
const MAX_MODEL_BYTES = 1024 * 1024;

function modelFiles(directory, found = []) {
	for (const entry of readdirSync(directory, { withFileTypes: true })) {
		const path = join(directory, entry.name);
		if (entry.isDirectory()) modelFiles(path, found);
		else if (/\.(glb|gltf)$/i.test(entry.name)) found.push(path);
	}
	return found;
}

function checkSelfContained(path, bytes) {
	if (path.toLowerCase().endsWith(".glb")) return;
	const document = JSON.parse(bytes.toString("utf8"));
	for (const key of ["buffers", "images"]) {
		for (const item of document[key] ?? []) {
			if (item.uri === undefined) {
				// A glTF buffer must embed its bytes; only an image may point at a
				// bufferView instead.
				if (key === "buffers") throw new Error("a buffer has no uri");
				continue;
			}
			if (!item.uri.startsWith("data:")) {
				throw new Error(`${key} uri '${item.uri}' is not an embedded data: URI`);
			}
		}
	}
}

function checkAnimations(document) {
	const names = new Set();
	for (const animation of document.getRoot().listAnimations()) {
		const name = animation.getName();
		if (!name) throw new Error("an animation has no name");
		if (names.has(name)) throw new Error(`duplicate animation name '${name}'`);
		names.add(name);
	}
}

const io = new NodeIO();
let failures = 0;

for (const path of modelFiles(MODS)) {
	const label = relative(ROOT, path);
	try {
		const bytes = readFileSync(path);
		if (bytes.length > MAX_MODEL_BYTES) {
			throw new Error(`${bytes.length} bytes exceeds the 1 MiB limit`);
		}
		checkSelfContained(path, bytes);
		const document = await io.read(path);
		if (document.getRoot().listScenes().length === 0) throw new Error("no scene");
		checkAnimations(document);
		console.log(`ok ${label}`);
	} catch (error) {
		failures += 1;
		console.error(`FAIL ${label}: ${error.message}`);
	}
}

if (failures > 0) process.exit(1);
