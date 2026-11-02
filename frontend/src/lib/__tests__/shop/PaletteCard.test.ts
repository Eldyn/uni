import { afterEach, describe, expect, it, vi } from "vitest";
import { cleanup, fireEvent, render, screen } from "@testing-library/svelte";
import PaletteCard from "$components/shop/PaletteCard.svelte";
import paletteSource from "../../components/shop/PaletteCard.svelte?raw";
import type { Loadout, Palette } from "$lib/avatar/types";
import swatchesSource from "../../components/shop/PaletteSwatches.svelte?raw";

vi.mock("$lib/avatar/useBakedAvatar.svelte", () => ({
	createBakedAvatar: () => ({ url: null, set: vi.fn(), destroy: vi.fn() })
}));

const PALETTE: Palette = {
	id: "uni:neon",
	name: "Neon",
	price: 250,
	swatches: [
		{ id: "uni:neon:hot", hex: "#ff2d95", price: 250, rarity: "rare" },
		{ id: "uni:neon:volt", hex: "#00e5ff", price: 600, rarity: "epic" }
	]
};

const VIEWER: Loadout = { shape: "uni:round", skin: "basic:green", slots: {} };

function renderCard(props: Record<string, unknown> = {}) {
	const onselect = vi.fn();
	const utils = render(PaletteCard, {
		props: {
			palette: PALETTE,
			owned: new Set<string>(),
			viewer: VIEWER,
			selected: true,
			onselect,
			...props
		}
	});
	return { onselect, ...utils };
}

/** The declarations of one CSS rule, read straight from the component source. */
function cssBlock(source: string, selector: string): string {
	const escaped = selector.replace(/[.*+?^${}()|[\]\\]/g, "\\$&");
	const match = source.match(new RegExp(`${escaped}\\s*\\{([^}]*)\\}`));
	if (!match) throw new Error(`rule not found: ${selector}`);
	return match[1];
}

afterEach(cleanup);

describe("PaletteCard", () => {
	it("shows the strip preview, the name, the rarity and the palette price", () => {
		const { container } = renderCard();

		const strip = container.querySelector('[data-mode="strip"]');
		expect(strip).toBeTruthy();
		expect(
			[...strip!.querySelectorAll<HTMLElement>(".palette-cell")].map((cell) => cell.dataset.hex)
		).toEqual(["#ff2d95", "#00e5ff"]);
		expect(screen.getByText("Neon")).toBeInTheDocument();
		expect(screen.getByText("250")).toBeInTheDocument();
		expect(container.querySelector('[data-rarity="epic"]')).not.toBeNull();
		expect(container.querySelector(".pixel-bordered")).toBeNull();
	});

	it("names the card by the palette, not by its decorative preview", () => {
		renderCard();

		const card = screen.getByRole("button");
		expect(card.querySelector(".palette-card-art")).toHaveAttribute("aria-hidden", "true");
		expect(card).toHaveAccessibleName(/^Neon/);
	});

	it("prices the palette itself, not its cheapest swatch", () => {
		renderCard({ palette: { ...PALETTE, price: 900 } });

		expect(screen.getByText("900")).toBeInTheDocument();
		expect(screen.queryByText("250")).toBeNull();
	});

	it("shows OWNED instead of the price when the palette is owned", () => {
		renderCard({ owned: new Set(["uni:neon"]) });

		expect(screen.getByText("OWNED")).toBeInTheDocument();
		expect(screen.queryByText("250")).toBeNull();
	});

	it("does not count a single owned swatch as owning the palette", () => {
		renderCard({ owned: new Set(["uni:neon:hot"]) });

		expect(screen.queryByText("OWNED")).toBeNull();
		expect(screen.getByText("250")).toBeInTheDocument();
	});

	it("calls onselect on click and Enter", async () => {
		const { container, onselect } = renderCard();
		const card = container.querySelector<HTMLElement>(".palette-card");
		if (!card) throw new Error("no palette card");

		await fireEvent.click(card);
		await fireEvent.keyDown(card, { key: "Enter" });
		expect(onselect).toHaveBeenCalledTimes(2);
	});

	it("keeps the art square after a live resize", () => {
		const tile = cssBlock(paletteSource, ".palette-card-art");
		expect(tile).toMatch(/aspect-ratio:\s*1/);
		expect(tile).toMatch(/grid-template-columns:\s*minmax\(0,\s*1fr\)/);
		expect(tile).toMatch(/overflow:\s*hidden/);
	});

	it("stays inside its square frame with the strip overlaid", () => {
		const frame = cssBlock(paletteSource, ".palette-card :global(.rarity-frame)");
		expect(frame).toMatch(/aspect-ratio:\s*1/);

		const footer = cssBlock(paletteSource, ".palette-card-footer");
		expect(footer).toMatch(/position:\s*absolute/);
		expect(footer).toMatch(/bottom:\s*0/);
	});

	it("fills the card with a fluid six-column grid of square cells", () => {
		const grid = cssBlock(swatchesSource, ".palette-swatches");
		expect(grid).toMatch(/width:\s*100%/);
		expect(grid).toMatch(/grid-template-columns:\s*repeat\(6, minmax\(0, 1fr\)\)/);
		expect(grid).toMatch(/grid-auto-rows:\s*1fr/);
		// INFO: the cap keeps a wide card from growing past the requested cell size.
		expect(swatchesSource).toContain("--swatch-cap: {cap}");
		expect(swatchesSource).toContain("const cap = $derived(`${size * 6 + 5}px`);");
		expect(grid).toMatch(/max-width:\s*var\(--swatch-cap\)/);
		expect(cssBlock(swatchesSource, ".palette-cell")).toMatch(/aspect-ratio:\s*1/);
	});
});
