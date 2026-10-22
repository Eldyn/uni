// The customisation hub is the avatar wardrobe: it lists only the avatar
// categories and their owned items, and the For you row follows
// `/shop/popular` without surfacing Shop-only items.

import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import { cleanup, fireEvent, render, screen } from "@testing-library/svelte";
import { flushSync } from "svelte";
import MockThrelte from "$lib/__tests__/components/MockThrelte.svelte";
import CustomisationScreen from "$components/customisation/CustomisationScreen.svelte";
import { setCatalogueForTest } from "$lib/avatar/catalogue";
import { setShopBackend, storeShop } from "$lib/stores/shop.svelte";
import { avatarFixture, FIXTURE_BOB } from "$lib/__tests__/avatar/avatarFixture";
import type { Catalogue, CatalogueItem, CosmeticSlot } from "$lib/avatar/types";
import type { PopularItem } from "$lib/shop/shopBackend";

vi.mock("@threlte/core", () => ({
	Canvas: MockThrelte,
	T: new Proxy(
		{},
		{
			get: () => MockThrelte
		}
	)
}));

const { storeAuth } = vi.hoisted(() => ({
	storeAuth: { isLoggedIn: true, isGuest: false }
}));

const { storeAvatar } = vi.hoisted(() => ({
	storeAvatar: { loadout: null, status: "idle", fetchMine: vi.fn() }
}));

const { storeNavigation } = vi.hoisted(() => ({
	storeNavigation: { goto: vi.fn(), openWardrobe: vi.fn() }
}));

const { shopMock } = vi.hoisted(() => ({
	shopMock: {
		balance: 1500,
		owned: new Set<string>(),
		buy: vi.fn(),
		fetchMine: vi.fn(),
		needsLogin: false,
		popular: vi.fn()
	}
}));

vi.mock("$stores/auth.svelte", () => ({ storeAuth }));
vi.mock("$stores/avatar.svelte", () => ({ storeAvatar }));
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

const STARTERS = ["uni:round", "uni:eyes_dot", "uni:mouth_smile"];

const COSMETIC_ID = "uni:card_face_midnight";

const POPULAR: PopularItem[] = [
	{ item: "uni:eyes_wide", purchases: 12, wishlists: 9 },
	{ item: COSMETIC_ID, purchases: 8, wishlists: 6 }
];

function cosmetic(id: string, slot: CosmeticSlot, name: string, path: string): CatalogueItem {
	return {
		id,
		slot,
		name,
		asset: { kind: "still", path, bob: FIXTURE_BOB },
		regions: 0,
		tint: "none",
		rarity: "rare",
		price: 400
	};
}

function catalogueWithCosmetics(): Catalogue {
	const catalogue = avatarFixture();
	catalogue.items.push(
		cosmetic(COSMETIC_ID, "card_face", "Midnight", "cards/skins/midnight"),
		cosmetic("uni:card_back_stars", "card_back", "Stars", "cards/backs/stars.png"),
		cosmetic("uni:playmat_dusk", "playmat", "Dusk", "playmat/dusk.png")
	);
	return catalogue;
}

function content(container: HTMLElement): HTMLElement {
	const element = container.querySelector<HTMLElement>("[data-active-category]");
	if (!element) throw new Error("no active category content");
	return element;
}

function itemIds(container: HTMLElement): string[] {
	return [...container.querySelectorAll<HTMLElement>("[data-item-id]")].map(
		(card) => card.dataset.itemId ?? ""
	);
}

beforeEach(() => {
	setCatalogueForTest(catalogueWithCosmetics());
	setShopBackend(shopMock);
	storeShop.reset();

	shopMock.owned = new Set([...STARTERS, "uni:eyes_wide", COSMETIC_ID]);
	shopMock.fetchMine.mockResolvedValue(undefined);
	shopMock.popular.mockResolvedValue({ ok: true, items: POPULAR });

	storeAuth.isLoggedIn = true;
	storeAuth.isGuest = false;
	storeAvatar.loadout = null;
	storeAvatar.status = "idle";
	storeAvatar.fetchMine.mockResolvedValue(undefined);

	storeNavigation.goto.mockReset();
	storeNavigation.openWardrobe.mockReset();
});

afterEach(() => {
	cleanup();
	vi.restoreAllMocks();
});

describe("CustomisationScreen", () => {
	it("renders the live avatar preview", () => {
		const { container } = render(CustomisationScreen);
		flushSync();

		expect(screen.getByRole("region", { name: "Preview" })).toBeInTheDocument();
		expect(container.querySelector(".avatar-stage")).not.toBeNull();
	});

	it("lists every avatar category exactly once and no Shop category", () => {
		const { container } = render(CustomisationScreen);
		flushSync();

		for (const label of [
			"Bases",
			"Hairs",
			"Eyes",
			"Mouths",
			"Facial hair",
			"Bodywear",
			"Motifs",
			"Sets"
		]) {
			expect(screen.getAllByRole("button", { name: label })).toHaveLength(1);
		}
		expect(container.querySelectorAll("[data-category]")).toHaveLength(8);
		expect(screen.queryByRole("button", { name: "Table" })).toBeNull();
		expect(screen.queryByRole("button", { name: "Rules" })).toBeNull();
	});

	it("lists only the selected category's slot", async () => {
		const { container } = render(CustomisationScreen);
		flushSync();

		await vi.waitFor(() =>
			expect(container.querySelector("[data-active-category]")).not.toBeNull()
		);
		const eyes = screen.getByRole("button", { name: "Eyes" });
		await fireEvent.click(eyes);
		flushSync();

		expect(itemIds(content(container)).sort()).toEqual(["uni:eyes_dot", "uni:eyes_wide"]);
	});

	it("keeps the preview on the selected avatar item", async () => {
		const { container } = render(CustomisationScreen);
		flushSync();

		await fireEvent.click(screen.getByRole("button", { name: "Eyes" }));
		const tile = content(container).querySelector<HTMLElement>(
			'[data-item-id="uni:eyes_wide"] .item-tile-open'
		);
		if (!tile) throw new Error("no eyes_wide tile");
		await fireEvent.click(tile);
		flushSync();

		const preview = screen.getByRole("region", { name: "Preview" });
		expect(preview).toHaveAttribute("data-preview-item", "uni:eyes_wide");
		expect(preview).toHaveAttribute("data-preview-eyes", "uni:eyes_wide");
	});

	it("opens the wardrobe editor on the category's slot", async () => {
		render(CustomisationScreen);
		flushSync();

		await fireEvent.click(screen.getByRole("button", { name: "Eyes" }));
		await fireEvent.click(screen.getByRole("button", { name: "Edit look" }));

		expect(storeNavigation.openWardrobe).toHaveBeenCalledWith("eyes");
	});

	it("drops the Shop-only items, so a removed item links nowhere", async () => {
		const { container } = render(CustomisationScreen);
		flushSync();

		await vi.waitFor(() => expect(shopMock.popular).toHaveBeenCalled());
		flushSync();

		expect(container.querySelector(`[data-item-id="${COSMETIC_ID}"]`)).toBeNull();
		expect(container.querySelector("[data-table-slot]")).toBeNull();
		expect(screen.queryByRole("link")).toBeNull();
	});

	it("has no description panel", () => {
		const { container } = render(CustomisationScreen);
		flushSync();

		expect(container.querySelector(".customisation-description")).toBeNull();
		expect(screen.queryByRole("region", { name: "Description" })).toBeNull();
	});

	it("shows the For you row first in a category and does not repeat its items", async () => {
		const { container } = render(CustomisationScreen);
		flushSync();

		await fireEvent.click(screen.getByRole("button", { name: "Eyes" }));
		flushSync();

		const rows = content(container).querySelectorAll("[data-row]");
		expect(rows[0]).toHaveAttribute("data-row", "for-you");
		expect(
			container.querySelectorAll('[data-active-category] [data-item-id="uni:eyes_wide"]')
		).toHaveLength(1);
	});

	it("hides the For you row when the popular list is empty", async () => {
		shopMock.popular.mockResolvedValue({ ok: true, items: [] });
		const { container } = render(CustomisationScreen);
		flushSync();

		await vi.waitFor(() => expect(shopMock.popular).toHaveBeenCalled());
		flushSync();

		expect(container.querySelector('[data-row="for-you"]')).toBeNull();
		expect(screen.queryByText("For you")).toBeNull();
	});
});
