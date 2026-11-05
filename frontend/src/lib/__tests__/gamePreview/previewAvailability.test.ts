import { describe, it, expect, beforeEach, vi } from "vitest";

const { game, webgl, auth } = vi.hoisted(() => ({
	game: { inMatch: false, lastSeq: null as number | null, matchIntroPending: false },
	webgl: { hardwareAccelerated: true, reducedMotion: false },
	auth: { username: "alice" }
}));

vi.mock("$stores/game.svelte", () => ({ storeGame: game }));
vi.mock("$stores/webglCapability.svelte", () => ({ storeWebglCapability: webgl }));
vi.mock("$stores/auth.svelte", () => ({ storeAuth: auth }));

import { gamePreviewAvailable } from "$lib/gamePreview/previewAvailability";

describe("gamePreviewAvailable", () => {
	beforeEach(() => {
		game.inMatch = false;
		game.lastSeq = null;
		game.matchIntroPending = false;
		webgl.hardwareAccelerated = true;
		webgl.reducedMotion = false;
		auth.username = "alice";
	});

	it("is true outside a match with WebGL and a username", () => {
		expect(gamePreviewAvailable()).toBe(true);
	});

	it("is false in a real match", () => {
		game.inMatch = true;
		expect(gamePreviewAvailable()).toBe(false);
	});

	it("is false once real match frames arrived before the snapshot", () => {
		game.lastSeq = 3;
		expect(gamePreviewAvailable()).toBe(false);
	});

	it("is false while a match_start waits for its snapshot", () => {
		game.matchIntroPending = true;
		expect(gamePreviewAvailable()).toBe(false);
	});

	it("is false without hardware WebGL, with reduced motion or without a username", () => {
		webgl.hardwareAccelerated = false;
		expect(gamePreviewAvailable()).toBe(false);
		webgl.hardwareAccelerated = true;
		webgl.reducedMotion = true;
		expect(gamePreviewAvailable()).toBe(false);
		webgl.reducedMotion = false;
		auth.username = "";
		expect(gamePreviewAvailable()).toBe(false);
	});
});
