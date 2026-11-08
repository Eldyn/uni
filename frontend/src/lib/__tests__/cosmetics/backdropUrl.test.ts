import { describe, expect, it } from "vitest";
import { backdropUrl } from "$lib/cosmetics/backdropUrl";

describe("backdropUrl", () => {
	it("is null with no background equipped", () => {
		expect(backdropUrl(null)).toBeNull();
	});

	it("is null for an unknown item", () => {
		expect(backdropUrl("uni:backdrop_missing")).toBeNull();
	});

	it("is null for an item from another slot", () => {
		expect(backdropUrl("uni:playmat_dusk")).toBeNull();
	});

	it("resolves a background item to its art under /assets", () => {
		expect(backdropUrl("uni:backdrop_midnight")).toBe("/assets/backdrops/midnight.png");
		expect(backdropUrl("uni:backdrop_dusk_sky")).toBe("/assets/backdrops/dusk_sky.png");
	});
});
