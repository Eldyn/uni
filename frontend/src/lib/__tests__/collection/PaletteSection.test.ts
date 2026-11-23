// The collection's Palettes section: an Owned grid and an All grid of paid
// palette tiles with a swatch strip and a name, a price on the locked ones,
// an empty Owned grid that points to the Shop, and the picked palette's hue
// cycle with an Owned or Buy action.

import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import { cleanup, fireEvent, render, screen, within } from "@testing-library/svelte";
import { flushSync } from "svelte";
import PaletteSection from "$components/collection/PaletteSection.svelte";
import paletteSectionSource from "../../components/collection/PaletteSection.svelte?raw";
import { setCatalogueForTest } from "$lib/avatar/catalogue";
import { avatarFixture } from "$lib/__tests__/avatar/avatarFixture";
import type { Catalogue, Loadout } from "$lib/avatar/types";

const { storeNavigation } = vi.hoisted(() => ({
	storeNavigation: { goto: vi.fn() }
}));

vi.mock("$stores/navigation.svelte", () => ({ storeNavigation }));
vi.mock("$lib/avatar/useBakedAvatar.svelte", () => ({
	createBakedAvatar: () => ({
		get url() {
			return null;
		},
		set: vi.fn(),
		destroy: vi.fn()
	})
}));

const VIEWER: Loadout = { shape: "uni:round", skin: "basic:red", slots: {} };

function catalogueWithPastel(): Catalogue {
	const catalogue = avatarFixture();
	catalogue.palettes.push({
		id: "uni:pastel",
		name: "Pastel",
		price: 200,
		swatches: [{ id: "uni:pastel:mint", hex: "#a8e6cf" }]
	});
	return catalogue;
}

function grid(name: string): HTMLElement {
	const heading = screen.getByRole("heading", { name });
	const section = heading.closest("section");
	if (!section) throw new Error(`no section for ${name}`);
	return section;
}

function tileIds(section: HTMLElement): string[] {
	return [...section.querySelectorAll<HTMLElement>(".palette-tile")].map(
		(tile) => tile.dataset.paletteId ?? ""
	);
}

function renderSection(props: Record<string, unknown> = {}) {
	const onselect = vi.fn();
	const onbuy = vi.fn();
	const utils = render(PaletteSection, {
		props: {
			viewer: VIEWER,
			owned: new Set<string>(),
			selectedId: null,
			onselect,
			onbuy,
			...props
		}
	});
	flushSync();
	return { onselect, onbuy, ...utils };
}

beforeEach(() => {
	setCatalogueForTest(catalogueWithPastel());
	storeNavigation.goto.mockReset();
});

afterEach(cleanup);

describe("PaletteSection grids", () => {
	it("lists owned paid palettes under Owned and every paid palette under All", () => {
		renderSection({ owned: new Set(["uni:pastel"]) });

		expect(tileIds(grid("Owned"))).toEqual(["uni:pastel"]);
		expect(tileIds(grid("All")).sort()).toEqual(["uni:neon", "uni:pastel"]);
	});

	it("draws each tile with a swatch strip and a name, and a price only when locked", () => {
		const { container } = renderSection({ owned: new Set(["uni:pastel"]) });

		const neon = container.querySelector<HTMLElement>('.palette-tile[data-palette-id="uni:neon"]');
		expect(neon?.querySelector('[data-mode="strip"]')).not.toBeNull();
		expect(neon).toHaveTextContent("Neon");
		expect(neon?.querySelector(".palette-tile-price")).toHaveTextContent("250");
		expect(neon?.dataset.state).toBe("locked");

		const pastel = within(grid("Owned")).getByRole("button", { name: /pastel/i });
		expect(pastel.querySelector(".palette-tile-price")).toBeNull();
		expect(pastel.dataset.state).toBe("owned");
	});

	it("keeps the starter palette out of both grids", () => {
		const { container } = renderSection();

		expect(container.querySelector('[data-palette-id="basic"]')).toBeNull();
	});

	it("points an empty Owned grid to the Shop", async () => {
		renderSection();

		const owned = grid("Owned");
		expect(owned).toHaveTextContent("Nothing yet.");
		const prompt = owned.querySelector<HTMLElement>(".owned-empty")!;
		const browse = within(owned).getByRole("button", { name: /browse shop/i });
		expect(prompt).toHaveClass("pixel-bordered");
		expect(prompt).not.toHaveClass("pixel-corners");
		expect(browse).toHaveClass("pixel-bordered");
		expect(browse).not.toHaveClass("pixel-corners");
		const css = paletteSectionSource.slice(paletteSectionSource.indexOf("<style>"));
		expect(css).toMatch(/\.owned-empty\s*\{[^}]*--pc-fill:\s*var\(--surface-deep\)/);
		expect(css).toMatch(/\.browse-shop\s*\{[^}]*--pc-border:\s*var\(--accent\)/);
		expect(css).not.toMatch(/\.browse-shop\s*\{[^}]*border:\s*2px solid/);
		await fireEvent.click(browse);

		expect(storeNavigation.goto).toHaveBeenCalledWith("shop");
	});

	it("keeps exactly one tab stop per grid", () => {
		renderSection({ owned: new Set(["uni:pastel", "uni:neon"]) });

		for (const name of ["Owned", "All"]) {
			const tabbable = [...grid(name).querySelectorAll<HTMLElement>(".palette-tile")].filter(
				(tile) => tile.tabIndex === 0
			);
			expect(tabbable).toHaveLength(1);
		}
	});

	it("reports the tapped palette", async () => {
		const { container, onselect } = renderSection();

		await fireEvent.click(
			container.querySelector<HTMLElement>('.palette-tile[data-palette-id="uni:neon"]')!
		);

		expect(onselect).toHaveBeenCalledWith(expect.objectContaining({ id: "uni:neon" }));
	});
});

describe("PaletteSection selection", () => {
	it("shows no action bar until a palette is picked", () => {
		const { container } = renderSection();

		expect(container.querySelector(".palette-action")).toBeNull();
	});

	it("shows the picked locked palette's hue cycle, name and Buy price", async () => {
		const { container, onbuy } = renderSection({ selectedId: "uni:neon" });

		const action = container.querySelector<HTMLElement>(".palette-action");
		if (!action) throw new Error("no action bar");
		expect(action.querySelector('[data-mode="cycle"]')).not.toBeNull();
		expect(action).toHaveTextContent("Neon");
		const buy = within(action).getByRole("button", { name: /buy/i });
		expect(buy).toHaveTextContent("250");

		await fireEvent.click(buy);
		expect(onbuy).toHaveBeenCalledWith(expect.objectContaining({ id: "uni:neon" }));
	});

	it("marks the picked tile and offers a disabled Owned for an owned palette", () => {
		const { container } = renderSection({
			owned: new Set(["uni:pastel"]),
			selectedId: "uni:pastel"
		});

		const action = container.querySelector<HTMLElement>(".palette-action");
		if (!action) throw new Error("no action bar");
		expect(within(action).getByRole("button", { name: "Owned" })).toBeDisabled();
		expect(within(action).queryByRole("button", { name: /buy/i })).toBeNull();
		for (const tile of container.querySelectorAll<HTMLElement>(
			'.palette-tile[data-palette-id="uni:pastel"]'
		)) {
			expect(tile).toHaveAttribute("aria-pressed", "true");
		}
	});
});

describe("PaletteSection styles", () => {
	function rule(selector: string): string {
		const escaped = selector.replace(/[.*+?^${}()|[\]\\]/g, "\\$&");
		return paletteSectionSource.match(new RegExp(`${escaped}\\s*\\{[^}]*\\}`))?.[0] ?? "";
	}

	it("fits the rarity pill to its label inside the pixel-bordered inset", () => {
		const pill = rule(".action-rarity");
		expect(pill).toMatch(/display:\s*inline-flex/);
		expect(pill).toMatch(/align-items:\s*center/);
		expect(pill).toMatch(/line-height:\s*1;/);
		expect(pill).toMatch(/padding:\s*calc\([^;]*var\(--pc-width, 2px\)\)/);
		expect(pill).toMatch(/white-space:\s*nowrap/);
	});
});
