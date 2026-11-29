import { describe, expect, it } from "vitest";
import { existsSync } from "node:fs";
import { dirname, join, resolve } from "node:path";
import { fileURLToPath } from "node:url";
import { SFX_CATALOG } from "$data/audioCatalogs";

/**
 * Every sfx id the client plays resolves in `SFX_CATALOG`, and every catalogue
 * variant points at a file that exists under `public/assets/audio/sfx`.
 */

// `new URL(relative, import.meta.url)` is rewritten by Vite into an asset URL,
// so the served path is derived from the module file instead.
const publicDirectory = resolve(dirname(fileURLToPath(import.meta.url)), "../../../../public");

function assetFile(src: string): string {
	return join(publicDirectory, src.replace(/^\//, ""));
}

const sourceFiles = import.meta.glob(["../../../**/*.ts", "../../../**/*.svelte"], {
	eager: true,
	query: "?raw",
	import: "default"
}) as Record<string, string>;

const placeholders = [
	"sfx.color.confirm",
	"sfx.draw-stack.increase",
	"sfx.match.interrupted",
	"sfx.lobby.promote",
	"sfx.lobby.kick",
	"sfx.lobby.start",
	"sfx.lobby.create",
	"sfx.lobby.join",
	"sfx.lobby.leave"
];

function playedIds(): string[] {
	const ids = new Set<string>();
	for (const [path, source] of Object.entries(sourceFiles)) {
		if (path.includes("__tests__") || path.includes(".test.")) continue;
		for (const match of source.matchAll(/playSfx\(\s*["']([^"']+)["']/g)) {
			ids.add(match[1]!);
		}
	}
	return [...ids].sort();
}

describe("SFX catalogue guard", () => {
	it("resolves every literal playSfx id in the source", () => {
		const missing = playedIds().filter((id) => !SFX_CATALOG[id]);
		expect(missing, `unregistered sfx ids: ${missing.join(", ")}`).toEqual([]);
	});

	it("has an entry and an existing file for the nine v0.7 cues", () => {
		for (const id of placeholders) {
			const def = SFX_CATALOG[id];
			expect(def, `missing catalogue entry for ${id}`).toBeDefined();
			expect(def!.variants.length, `no variant for ${id}`).toBeGreaterThan(0);
			for (const src of def!.variants) {
				const file = assetFile(src);
				expect(existsSync(file), `missing file ${src} for ${id}`).toBe(true);
			}
		}
	});

	it("points every catalogue variant at an existing file", () => {
		for (const [id, def] of Object.entries(SFX_CATALOG)) {
			for (const src of def.variants) {
				const file = assetFile(src);
				expect(existsSync(file), `missing file ${src} for ${id}`).toBe(true);
			}
		}
	});
});
