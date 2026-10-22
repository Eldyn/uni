import { describe, it, expect } from "vitest";
import { pathForScreen, screenForPath } from "$lib/stores/navigation.svelte";
import type { AppScreen } from "$lib/stores/navigation.svelte";

describe("pathForScreen / screenForPath", () => {
	it.each([
		["main", "/"],
		["lobbies", "/browse"],
		["lobby", "/lobby"],
		["game", "/play"],
		["stats", "/profile/stats"],
		["customisation", "/customisation"]
	] satisfies Array<[AppScreen, string]>)("%s maps to %s and back", (screen, path) => {
		expect(pathForScreen(screen)).toBe(path);
		expect(screenForPath(path)).toBe(screen);
	});

	it("returns null for an unrecognised path", () => {
		expect(screenForPath("/nonexistent")).toBeNull();
	});

	it("redirects the old wardrobe path to customisation", () => {
		expect(screenForPath("/wardrobe")).toBe("customisation");
		expect(pathForScreen("customisation")).toBe("/customisation");
	});
});
