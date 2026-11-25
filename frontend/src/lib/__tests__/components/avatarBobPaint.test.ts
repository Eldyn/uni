// The bob must stay off the paint path: the sheet is one element wide, it
// moves by a compositor translate, and a clipped box shows one frame. A jsdom
// run cannot count repaints, so this pins the properties that decide it.
import { describe, it, expect } from "vitest";
import spriteSource from "$components/common/AvatarSprite.svelte?raw";
import gaugeSource from "$components/lobby/OccupancyGauge.svelte?raw";
import lobbySource from "$components/lobby/LobbyScreen.svelte?raw";
import { FRAME_COUNT } from "$lib/avatar/types";

const keyframes = spriteSource.slice(spriteSource.indexOf("@keyframes"));

describe("avatar bob paint cost", () => {
	it("walks the sheet with translate, not background-position", () => {
		expect(keyframes).toMatch(/translate:\s*0 0;/);
		expect(keyframes).toMatch(/translate:\s*-100% 0;/);
		expect(spriteSource).not.toContain("background-position");
	});

	it("animates no property that triggers layout or paint", () => {
		const body = keyframes.slice(keyframes.indexOf("{"));
		expect(body).not.toMatch(/background|width|height|top|left|margin|padding/);
	});

	it("clips one frame of a box that keeps its size", () => {
		expect(spriteSource).toMatch(/overflow:\s*hidden/);
		expect(spriteSource).toMatch(/contain:\s*paint/);
		expect(spriteSource).toMatch(/width:\s*calc\(var\(--avatar-frames\) \* 100%\)/);
		expect(spriteSource).toContain("{FRAME_COUNT}");
		expect(spriteSource).toMatch(/will-change:\s*transform/);
	});

	it.each([
		["OccupancyGauge", gaugeSource],
		["LobbyScreen", lobbySource]
	])("%s keeps the shared strip walk instead of repainting it", (_name, source) => {
		expect(source).not.toContain("background-position");
		expect(source).not.toContain("jump-none");
	});
});

describe("avatar bob frame count", () => {
	it("one step per frame across the full sheet", () => {
		const strip = spriteSource.slice(
			spriteSource.indexOf('class="avatar-sprite-strip"'),
			spriteSource.indexOf("</div>", spriteSource.indexOf('class="avatar-sprite-strip"'))
		);
		expect(strip).toContain(`steps({FRAME_COUNT})`);
		expect(FRAME_COUNT).toBe(5);
	});
});
