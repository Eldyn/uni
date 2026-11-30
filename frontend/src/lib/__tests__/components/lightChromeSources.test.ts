// Source-level guard: the chrome surfaces named in the light-mode audit
// resolve to themed tokens, not flat dark values. Ratios live in
// contrast.test.ts; this file only pins where each paint comes from.

import { describe, expect, it } from "vitest";
import { readFileSync } from "node:fs";
import { resolve } from "node:path";

const components = resolve(__dirname, "../../components");
const read = (relative: string) => readFileSync(resolve(components, relative), "utf8");

/** CSS comments removed, so a comment can never satisfy a paint check. */
const withoutComments = (css: string) => css.replace(/\/\*[\s\S]*?\*\//g, "");

/** The declarations of one rule, or null when the selector is not styled. */
function ruleBody(css: string, selector: string): string | null {
	const escaped = selector.replace(/[.*+?^${}()|[\]\\]/g, "\\$&");
	return css.match(new RegExp(`${escaped}\\s*\\{([^}]*)\\}`, "s"))?.[1] ?? null;
}

/** The `<style>` block of a component, comments stripped. */
function styleOf(relative: string): string {
	return withoutComments(read(relative).split("<style>")[1] ?? "");
}

describe("light-mode chrome resolves to themed tokens", () => {
	it("home dock dither follows --bg, not a pinned near-black", () => {
		const style = styleOf("MainScreen.svelte");
		expect(style).not.toContain("rgba(16, 17, 22");
		const dock = ruleBody(style, ".dock-bg");
		expect(dock, ".dock-bg should be styled").not.toBeNull();
		expect(dock).toContain("var(--bg)");
	});

	it("home hero copy sits on a light-only scrim with full-strength text", () => {
		const source = read("MainScreen.svelte");
		const style = styleOf("MainScreen.svelte");
		expect(source).not.toMatch(/text-text\/\d+/);

		const lightAt = style.indexOf("@media (prefers-color-scheme: light)");
		expect(lightAt, "MainScreen should have a light-only block").toBeGreaterThan(-1);
		expect(
			ruleBody(style.slice(lightAt), ".hero-scrim"),
			"the light scrim should paint --bg"
		).toContain("var(--bg)");
		expect(
			ruleBody(style.slice(0, lightAt), ".hero-scrim"),
			"the base scrim should paint nothing, so dark keeps its hero art"
		).not.toMatch(/background/);
	});

	it("game-end you row uses the themed violet surface", () => {
		const popup = read("game/GameEndPopup.svelte");
		expect(popup).not.toContain("#3a1b5c");
		expect(popup).toMatch(/\.standing-item\.is-local \{[^}]*var\(--surface-violet\)/s);
	});

	it("decks and workshop leave the screen clear for the shell backdrop", () => {
		for (const file of ["decks/DecksScreen.svelte", "workshop/WorkshopScreen.svelte"]) {
			const source = read(file);
			expect(source, file).not.toContain("HOME_BACKGROUND_HINT_CSS");
			const screen = file.startsWith("decks") ? ".decks-screen" : ".workshop-screen";
			const body = ruleBody(styleOf(file), screen);
			expect(body, `${file} should style ${screen}`).not.toBeNull();
			// ShopBackdrop is fixed at z-index 0 behind the screen. Any paint
			// here hides the black hole on both screens, in both themes.
			expect(body, `${file} must not paint over the backdrop`).not.toMatch(/background/);
		}
	});

	it("stats rows paint themed surfaces and token rank colours", () => {
		const style = styleOf("stats/StatsScreen.svelte");
		expect(style).not.toMatch(/background(-color)?:\s*#[0-9a-fA-F]{3,8}/);
		expect(ruleBody(style, ".row:hover")).toContain("var(--surface-2)");
		expect(ruleBody(style, ".row.is-me")).toContain("var(--surface-violet)");
		expect(ruleBody(style, ".rank-silver")).toContain("var(--rank-silver)");
		expect(ruleBody(style, ".rank-bronze")).toContain("var(--rank-bronze)");
		expect(read("stats/StatsScreen.svelte")).not.toMatch(/\btext-white\b|\btext-black\b/);
	});

	it("the #888 muted text is a token", () => {
		expect(read("shell/NavBar.svelte")).not.toContain("#888");
		expect(read("lobby/LobbyScreen.svelte")).not.toContain("#888");
	});
});
