// The Default tile of one table slot: the standard art the game shows for an
// empty slot, drawn like a CollectionTile. A card face composes the base deck
// with its border, a board draws its felt full bleed, a background the flat
// table, a card back the base art.

import { afterEach, describe, expect, it, vi } from "vitest";
import { cleanup, render } from "@testing-library/svelte";
import { cardFaceUrl } from "$lib/cards/skinPaths";
import { PLAYMAT_POSTER_SHIFT, PLAYMAT_POSTER_WIDTH } from "$lib/components/game/three/playmatSrc";
import type { CosmeticSlot } from "$lib/avatar/types";
import DefaultTile from "$components/collection/DefaultTile.svelte";
import tileSource from "../../components/collection/DefaultTile.svelte?raw";

function renderTile(slot: CosmeticSlot) {
	return render(DefaultTile, {
		props: { slot, equipped: false, selected: false, onselect: vi.fn() }
	});
}

function rule(selector: string): string {
	const escaped = selector.replace(/[.[\]]/g, "\\$&");
	return tileSource.match(new RegExp(`\\n\\t\\.${escaped}\\s*\\{([^}]*)\\}`))?.[1] ?? "";
}

afterEach(cleanup);

describe("DefaultTile card face", () => {
	it("composes the base deck face with its standard border", () => {
		const { container } = renderTile("card_face");
		const face = container.querySelector(".tile-face .skin-face");

		expect(face?.getAttribute("data-face")).toBe("7");
		expect(face?.innerHTML).toContain(cardFaceUrl("7", null));
		expect(face?.innerHTML).toContain("/assets/cards/border.png");
		expect(container.querySelector("img.default-art")).toBeNull();
	});

	it("draws the composed card at a whole pixel scale", () => {
		const { container } = renderTile("card_face");
		const frame = container.querySelector<HTMLElement>(".skin-face");

		// INFO: jsdom reports a zero width, so the scale falls back to 1.
		expect(frame?.getAttribute("style")).toContain("width: 43px");
		expect(frame?.getAttribute("style")).toContain("height: 60px");
	});

	it("shows the base card back art", () => {
		const { container } = renderTile("card_back");

		expect(container.querySelector(".tile-face")).toBeNull();
		expect(container.querySelector("img.default-art")?.getAttribute("src")).toContain(
			"/assets/cards/back.png"
		);
	});
});

describe("DefaultTile board", () => {
	it("draws the base playmat as a full-bleed board", () => {
		const { container } = renderTile("playmat");
		const art = container.querySelector<HTMLImageElement>("img.default-art");

		expect(art?.getAttribute("src")).toContain("/assets/playmat.png");
		expect(art).toHaveClass("default-board");
		expect(art?.getAttribute("style")).toContain(`--mat-poster-width: ${PLAYMAT_POSTER_WIDTH}`);
		expect(art?.getAttribute("style")).toContain(`--mat-poster-shift: ${PLAYMAT_POSTER_SHIFT}`);
	});

	it("stretches the board to the felt, not the transparent sheet", () => {
		const boardRule = rule("default-board");

		expect(boardRule).toMatch(/width:\s*var\(--mat-poster-width\)/);
		expect(boardRule).toMatch(/translate\(calc\(-50% \+ var\(--mat-poster-shift\)\)/);
		expect(boardRule).toMatch(/padding:\s*0/);
		expect(boardRule).toMatch(/background:\s*none/);
	});
});

describe("DefaultTile background", () => {
	it("draws the flat table as a full-bleed swatch", () => {
		const { container } = renderTile("background");

		expect(container.querySelector("img")).toBeNull();
		expect(container.querySelector('.default-flat[data-slot="background"]')).toBeTruthy();
	});

	it("leaves no framed inset around the swatch", () => {
		const flatRule = rule("default-flat");

		expect(flatRule).toMatch(/inset:\s*0/);
		expect(flatRule).not.toMatch(/inset:\s*12%/);
		expect(flatRule).toMatch(/background-color:\s*var\(--table\)/);
	});
});

describe("DefaultTile frame", () => {
	it("keeps one state border and a square art box", () => {
		const tileRule = rule("default-tile");

		expect(tileRule).toMatch(/border:\s*2px dashed var\(--tile-border\)/);
		expect(tileSource).toMatch(/aspect-ratio:\s*1/);
		expect(tileSource).toMatch(/image-rendering:\s*pixelated/);
	});
});
