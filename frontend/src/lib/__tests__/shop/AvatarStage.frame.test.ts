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

	it("puts the sticky portrait stage on a full-width band, not on the stage box", () => {
		const band = avatarSectionSource.match(/\.avatar-stage-band\s*\{[^}]*\}/)?.[0] ?? "";
		expect(band).toMatch(/position:\s*sticky/);
		expect(band).toMatch(
			/background:\s*linear-gradient\([\s\S]*var\(--stage-band\)[\s\S]*transparent/
		);
		expect(band).not.toMatch(/border|box-shadow|outline/);
		const box = avatarSectionSource.match(/\.avatar-stage-box\s*\{[^}]*\}/)?.[0] ?? "";
		expect(box).not.toMatch(/position:\s*sticky/);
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
