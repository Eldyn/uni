import { describe, expect, it } from "vitest";

const nodeModule = (name: string) => import(/* @vite-ignore */ `node:${name}`);
const { readFileSync } = await nodeModule("fs");
const { dirname, join, resolve } = await nodeModule("path");
const { fileURLToPath } = await nodeModule("url");

const componentsRoot = resolve(dirname(fileURLToPath(import.meta.url)), "../../components");
const stageSource: string = readFileSync(join(componentsRoot, "shop/AvatarStage.svelte"), "utf8");
const avatarSectionSource: string = readFileSync(
	join(componentsRoot, "collection/AvatarSection.svelte"),
	"utf8"
);

/** The body of the first rule whose selector is `selector`. */
function ruleBody(source: string, selector: string): string {
	const start = source.indexOf(`${selector} {`);
	if (start < 0) return "";
	const open = source.indexOf("{", start);
	let depth = 0;
	for (let index = open; index < source.length; index += 1) {
		if (source[index] === "{") depth += 1;
		else if (source[index] === "}") {
			depth -= 1;
			if (depth === 0) return source.slice(open + 1, index);
		}
	}
	return "";
}

/** The body of the `@container avatar-section (min-width: 640px)` block. */
function wideBlock(source: string): string {
	const header = source.indexOf("@container avatar-section (min-width: 640px)");
	if (header < 0) return "";
	const open = source.indexOf("{", header);
	let depth = 0;
	for (let index = open; index < source.length; index += 1) {
		if (source[index] === "{") depth += 1;
		else if (source[index] === "}") {
			depth -= 1;
			if (depth === 0) return source.slice(open + 1, index);
		}
	}
	return "";
}

describe("AvatarStage frame", () => {
	it("draws no purple rim frame behind the avatar", () => {
		expect(stageSource).not.toContain("c084fc");
		expect(stageSource).not.toContain("ShaderMaterial");
	});

	it("the stage box in the wardrobe has no frame in any layout", () => {
		const rules = avatarSectionSource.match(/\.avatar-stage-box\s*\{[^}]*\}/g) ?? [];
		expect(rules.length).toBeGreaterThan(0);
		for (const rule of rules) {
			expect(rule).not.toMatch(/border|background|box-shadow|outline/);
		}
	});

	it("puts the sticky portrait stage on a spacer band with no fill", () => {
		const band = ruleBody(avatarSectionSource, ".avatar-stage-band");
		expect(band).toMatch(/position:\s*sticky/);
		expect(band).not.toMatch(/background|box-shadow|outline/);
		expect(avatarSectionSource).not.toContain("--stage-band");
		expect(avatarSectionSource).not.toContain("HOME_BACKGROUND_HINT_CSS");
		const box = ruleBody(avatarSectionSource, ".avatar-stage-box");
		expect(box).not.toMatch(/position:\s*sticky/);
	});

	it("centres the stage in the pane on the wide layout", () => {
		const side = ruleBody(wideBlock(avatarSectionSource), ".avatar-side");
		expect(side).toMatch(/position:\s*sticky/);
		expect(side).toMatch(/height:\s*100cqh/);
		expect(side).toMatch(/justify-content:\s*center/);
		const section = ruleBody(avatarSectionSource, ".avatar-section");
		expect(section).toMatch(/container:\s*avatar-section\s*\/\s*size/);
		expect(section).toMatch(/flex:\s*1 1 auto/);
		const layout = ruleBody(avatarSectionSource, ".avatar-layout");
		expect(layout).toMatch(/flex:\s*1 1 auto/);
	});

	it("keeps the bottom action bar slightly translucent so the backdrop never shows a hole", () => {
		const bar = avatarSectionSource.match(/\.slot-action\s*\{[^}]*\}/)?.[0] ?? "";
		expect(bar).toMatch(/background:\s*color-mix\(in srgb, var\(--surface\) 97%, transparent\)/);
	});

	it("has no rotation, drag or tilt code", () => {
		expect(stageSource).not.toContain("rotation.y");
		expect(stageSource).not.toContain("onpointerdown");
		expect(stageSource).not.toContain("cursor: grab");
	});
});
