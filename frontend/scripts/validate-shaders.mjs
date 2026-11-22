#!/usr/bin/env node
/**
 * Validates every mod fragment shader with the same limits the server probe
 * enforces. A shader is one UTF-8 file that defines `vec4 modFragment`; the
 * engine owns `#version`, extensions, includes and `main`.
 */

import { readFileSync, readdirSync } from "node:fs";
import { dirname, join, relative, resolve } from "node:path";
import { fileURLToPath } from "node:url";

const ROOT = resolve(dirname(fileURLToPath(import.meta.url)), "../..");
const MODS = join(ROOT, "mods");
const MAX_SHADER_BYTES = 64 * 1024;
const FORBIDDEN = ["#version", "#extension", "#include", "void main"];

function shaderFiles(directory, found = []) {
	for (const entry of readdirSync(directory, { withFileTypes: true })) {
		const path = join(directory, entry.name);
		if (entry.isDirectory()) shaderFiles(path, found);
		else if (/\.frag$/i.test(entry.name)) found.push(path);
	}
	return found;
}

function checkShader(bytes) {
	if (bytes.length > MAX_SHADER_BYTES) {
		throw new Error(`${bytes.length} bytes exceeds the 64 KiB limit`);
	}
	let source;
	try {
		source = new TextDecoder("utf-8", { fatal: true }).decode(bytes);
	} catch {
		throw new Error("the file is not valid UTF-8");
	}
	if (!source.includes("vec4 modFragment(")) {
		throw new Error("missing the `vec4 modFragment(vec2, vec4)` signature");
	}
	for (const directive of FORBIDDEN) {
		if (source.includes(directive)) throw new Error(`declares engine-owned \`${directive}\``);
	}
}

let failures = 0;

for (const path of shaderFiles(MODS)) {
	const label = relative(ROOT, path);
	try {
		checkShader(readFileSync(path));
		console.log(`ok ${label}`);
	} catch (error) {
		failures += 1;
		console.error(`FAIL ${label}: ${error.message}`);
	}
}

if (failures > 0) process.exit(1);
