import { beforeEach, describe, expect, it } from "vitest";
import { render } from "@testing-library/svelte";
import TableBackdrop from "$components/game/TableBackdrop.svelte";
import { storeCosmetics } from "$stores/cosmetics.svelte";
import {
	COSMETIC_VIEW_KEY,
	overrideCosmeticView,
	storeCosmeticView
} from "$lib/cosmetics/cosmeticView.svelte";
import boardSource from "../../components/game/GameBoard.svelte?raw";

function backdrop(): HTMLElement | null {
	return document.querySelector("[data-testid='table-backdrop']");
}

describe("TableBackdrop", () => {
	beforeEach(() => {
		storeCosmetics.reset();
	});

	it("renders nothing with no background equipped", () => {
		render(TableBackdrop);
		expect(backdrop()).toBeNull();
	});

	it("renders the equipped background as a decorative layer", () => {
		storeCosmetics.slots = { ...storeCosmetics.slots, background: "uni:backdrop_midnight" };
		render(TableBackdrop);

		const layer = backdrop();
		expect(layer).not.toBeNull();
		expect(layer?.getAttribute("aria-hidden")).toBe("true");
		expect(layer?.getAttribute("style")).toContain("/assets/backdrops/midnight.png");
	});

	it("renders the override background under a provider", () => {
		storeCosmetics.slots = { ...storeCosmetics.slots, background: "uni:backdrop_midnight" };
		const view = overrideCosmeticView(storeCosmeticView, () => ({
			background: "uni:backdrop_dusk_sky"
		}));
		render(TableBackdrop, { context: new Map([[COSMETIC_VIEW_KEY, view]]) });

		expect(backdrop()?.getAttribute("style")).toContain("/assets/backdrops/dusk_sky.png");
	});

	it("the game board draws it under the table canvas", () => {
		const sceneLayer = boardSource.slice(boardSource.indexOf('class="scene-layer"'));
		const backdropAt = sceneLayer.indexOf("<TableBackdrop />");
		expect(backdropAt).toBeGreaterThan(-1);
		expect(backdropAt).toBeLessThan(sceneLayer.indexOf("<Canvas>"));
	});

	it("an explicit null override shows the default table", () => {
		storeCosmetics.slots = { ...storeCosmetics.slots, background: "uni:backdrop_midnight" };
		const view = overrideCosmeticView(storeCosmeticView, () => ({ background: null }));
		render(TableBackdrop, { context: new Map([[COSMETIC_VIEW_KEY, view]]) });

		expect(backdrop()).toBeNull();
	});
});
