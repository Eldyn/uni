import fs from "node:fs";
import os from "node:os";
import path from "node:path";
import { afterEach, beforeEach, describe, expect, it } from "vitest";

type BuildPlugin = {
	name: string;
	configResolved?: (config: { build: { outDir: string } }) => void;
	closeBundle?: (this: { info: (message: string) => void }) => void | Promise<void>;
};

const BACKDROP_ART = "/assets/cards/backdrop/black_hole.png";
const DEFAULT_OUT_DIR = path.resolve("../public");

async function loadBuildPlugins(): Promise<BuildPlugin[]> {
	const { default: defineUserConfig } = await import("../../../../vite.config.js");
	const config = defineUserConfig({ command: "build", mode: "production" });
	return config.plugins as BuildPlugin[];
}

const listTree = (directory: string): string[] =>
	fs.existsSync(directory)
		? fs
				.readdirSync(directory, { recursive: true, encoding: "utf8" })
				.map((entry) => `${entry}:${fs.statSync(path.join(directory, entry)).mtimeMs}`)
				.sort()
		: [];

describe("build plugins honour the resolved outDir", () => {
	let outDir: string;

	beforeEach(() => {
		outDir = fs.mkdtempSync(path.join(os.tmpdir(), "uni-outdir-"));
	});

	afterEach(() => {
		fs.rmSync(outDir, { recursive: true, force: true });
	});

	it("renames, prunes and compresses inside the resolved outDir only", async () => {
		const plugins = await loadBuildPlugins();
		const byName = (name: string) => plugins.find((plugin) => plugin.name === name)!;

		const artPath = path.join(outDir, BACKDROP_ART);
		fs.mkdirSync(path.dirname(artPath), { recursive: true });
		fs.writeFileSync(artPath, "x".repeat(4096));
		fs.writeFileSync(path.join(outDir, "assets", "source.ase"), "aseprite");
		const defaultDirBefore = listTree(DEFAULT_OUT_DIR);

		for (const name of ["hash-public-assets", "prune-source-art", "gzip-assets"]) {
			byName(name).configResolved?.({ build: { outDir } });
		}
		const closeBundleContext = { info: () => {} };
		await byName("hash-public-assets").closeBundle!.call(closeBundleContext);
		await byName("prune-source-art").closeBundle!.call(closeBundleContext);
		await byName("gzip-assets").closeBundle!.call(closeBundleContext);

		expect(fs.existsSync(artPath)).toBe(false);
		const renamed = fs
			.readdirSync(path.dirname(artPath))
			.filter((file) => /^black_hole-[0-9a-f]{8}\.png/.test(file));
		expect(renamed.some((file) => file.endsWith(".png"))).toBe(true);
		expect(fs.existsSync(path.join(outDir, "assets", "source.ase"))).toBe(false);
		expect(renamed.some((file) => file.endsWith(".br") || file.endsWith(".gz"))).toBe(true);
		expect(listTree(DEFAULT_OUT_DIR)).toEqual(defaultDirBefore);
	});
});
