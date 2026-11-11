// The shop palette view: the frameless cycle stage, the sample items and the
// swatch strip with each colour's name, the info (name, rarity, price) and a
// sticky action bar with Buy or a disabled Owned. Palettes have no wishlist.

import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import { cleanup, fireEvent, render, screen } from "@testing-library/svelte";
import type { Palette } from "$lib/avatar/types";
import { setCatalogueForTest } from "$lib/avatar/catalogue";
import { avatarFixture, fullLoadout } from "$lib/__tests__/avatar/avatarFixture";

vi.mock("$lib/avatar/useBakedAvatar.svelte", () => ({
	createBakedAvatar: () => ({ url: null, set: vi.fn(), destroy: vi.fn() })
}));

import PaletteView from "$components/shop/PaletteView.svelte";
import viewSource from "../../components/shop/PaletteView.svelte?raw";

const NEON: Palette = {
	id: "uni:neon",
	name: "Neon",
	price: 250,
	swatches: [
		{ id: "uni:neon:hot", hex: "#ff2d95", price: 250, rarity: "rare" },
		{ id: "uni:neon:volt", hex: "#00e5ff", price: 600, rarity: "epic" }
	]
};

function renderView(props: Record<string, unknown> = {}) {
	const onbuy = vi.fn();
	const onclose = vi.fn();
	const utils = render(PaletteView, {
		props: {
			palette: NEON,
			owned: new Set<string>(),
			viewer: fullLoadout(),
			onbuy,
			onclose,
			...props
		}
	});
	return { onbuy, onclose, ...utils };
}

/** The declarations of one CSS rule, read straight from the component source. */
function cssBlock(source: string, selector: string): string {
	const escaped = selector.replace(/[.*+?^${}()|[\]\\]/g, "\\$&");
	const match = source.match(new RegExp(`${escaped}\\s*\\{([^}]*)\\}`));
	if (!match) throw new Error(`rule not found: ${selector}`);
	return match[1];
}

beforeEach(() => {
	setCatalogueForTest(avatarFixture());
});

afterEach(cleanup);

describe("PaletteView", () => {
	it("shows the cycle stage, then the samples and the strip", () => {
		const { container } = renderView();

		const stage = container.querySelector(".view-stage");
		expect(stage?.querySelector('[data-mode="cycle"]')).toBeTruthy();
		const samples = container.querySelector('[data-mode="samples"]');
		const strip = container.querySelector('[data-mode="strip"]');
		expect(samples).toBeTruthy();
		expect(strip).toBeTruthy();
		expect(
			stage!.compareDocumentPosition(samples!) & Node.DOCUMENT_POSITION_FOLLOWING
		).toBeTruthy();
	});

	it("names every colour of the strip", () => {
		renderView();

		expect(screen.getByText("Hot")).toBeInTheDocument();
		expect(screen.getByText("Volt")).toBeInTheDocument();
	});

	it("shows the name, the rarity label and the price", () => {
		const { container } = renderView();

		expect(screen.getByRole("heading", { level: 2, name: "Neon" })).toBeInTheDocument();
		expect(container.querySelector(".view-rarity")).toHaveTextContent(/epic/i);
		const action = container.querySelector<HTMLButtonElement>(".item-action")!;
		expect(action).toHaveTextContent("BUY");
		expect(action).toHaveTextContent("250");
		expect(action.querySelector(".blank-icon")).toBeTruthy();
	});

	it("focuses the palette name on open", () => {
		renderView();

		expect(document.activeElement).toBe(screen.getByRole("heading", { level: 2, name: "Neon" }));
	});

	it("calls onbuy from Buy and onclose from Back to shop", async () => {
		const { container, onbuy, onclose } = renderView();

		await fireEvent.click(container.querySelector(".item-action")!);
		expect(onbuy).toHaveBeenCalledTimes(1);

		await fireEvent.click(screen.getByRole("button", { name: "Back to shop" }));
		expect(onclose).toHaveBeenCalledTimes(1);
	});

	it("shows a disabled Owned once the palette is owned", () => {
		const { container, onbuy } = renderView({ owned: new Set(["uni:neon"]) });

		const action = container.querySelector<HTMLButtonElement>(".item-action")!;
		expect(action).toHaveTextContent("OWNED");
		expect(action).toBeDisabled();
		expect(action.dataset.state).toBe("owned");
		expect(onbuy).not.toHaveBeenCalled();
	});

	it("shows no action bar for an unowned palette that is not on sale", () => {
		const { container } = renderView({ palette: { ...NEON, price: 0 } });

		expect(container.querySelector(".action-bar")).toBeNull();
	});

	it("never offers a wishlist control", () => {
		const { container } = renderView();

		expect(container.querySelector(".wishlist-toggle")).toBeNull();
		expect(screen.queryByRole("button", { name: /wishlist/i })).toBeNull();
	});

	it("is a size container with a sticky action bar clear of the chat launcher", () => {
		expect(cssBlock(viewSource, ".palette-view")).toMatch(/container-type:\s*size/);
		const bar = cssBlock(viewSource, ".action-bar");
		expect(bar).toMatch(/position:\s*sticky/);
		expect(bar).toMatch(/bottom:\s*0/);
		expect(bar).toMatch(/padding-inline-end:\s*var\(--chat-launcher-reserve\)/);
	});

	it("draws no box behind the action bar and lets clicks through its gaps", () => {
		const bar = cssBlock(viewSource, ".action-bar");
		expect(bar).not.toMatch(/background|border|box-shadow/);
		expect(bar).toMatch(/pointer-events:\s*none/);
		expect(cssBlock(viewSource, ".action-bar > *")).toMatch(/pointer-events:\s*auto/);
	});

	it("keeps the disabled Owned button opaque over the shader backdrop", () => {
		const owned = cssBlock(viewSource, ".item-action:disabled");
		expect(owned).toMatch(/opacity:\s*1/);
		expect(owned).toMatch(/background:\s*color-mix\(/);
	});

	it("keeps the avatar stage frameless", () => {
		const stage = cssBlock(viewSource, ".view-stage");
		expect(stage).not.toMatch(/border|background|box-shadow/);
	});
});
