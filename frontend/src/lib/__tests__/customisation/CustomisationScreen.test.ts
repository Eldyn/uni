// The customisation hub's real contents: avatar categories list their slot's
// owned items, table cosmetics equip through `/cosmetics/me`, rule sets link to
// the Shop while unowned, and the For you row follows `/shop/popular`.

import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import { cleanup, fireEvent, render, screen, within } from "@testing-library/svelte";
import { flushSync } from "svelte";
import MockThrelte from "$lib/__tests__/components/MockThrelte.svelte";
import CustomisationScreen from "$components/customisation/CustomisationScreen.svelte";
import { setCatalogueForTest } from "$lib/avatar/catalogue";
import { setShopBackend, storeShop } from "$lib/stores/shop.svelte";
import { storeCosmetics } from "$stores/cosmetics.svelte";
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

const COSMETIC_IDS = ["uni:card_face_midnight", "uni:card_back_stars", "uni:playmat_dusk"];

const POPULAR: PopularItem[] = [
	{ item: "uni:eyes_wide", purchases: 12, wishlists: 9 },
	{ item: "uni:card_face_midnight", purchases: 8, wishlists: 6 }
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
		cosmetic("uni:card_face_midnight", "card_face", "Midnight", "cards/skins/midnight"),
		cosmetic("uni:card_back_stars", "card_back", "Stars", "cards/backs/stars.png"),
		cosmetic("uni:playmat_dusk", "playmat", "Dusk", "playmat/dusk.png")
	);
	return catalogue;
}

const fetchMock = vi.fn(async (input: RequestInfo | URL, init?: RequestInit) => {
	const url = String(input);
	if (url === "/cosmetics/me") {
		const slots: Record<CosmeticSlot, string | null> = {
			card_face: null,
			card_back: null,
			playmat: null
		};
		if (init?.method === "PUT" && init.body) {
			const body = JSON.parse(String(init.body)) as { slot: CosmeticSlot; item: string };
			slots[body.slot] = body.item;
		}
		return {
			ok: true,
			status: 200,
			json: async () => ({ slots })
		} as Response;
	}
	return {
		ok: false,
		status: 404,
		json: async () => ({ error: "not_found" })
	} as Response;
});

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
	vi.stubGlobal("fetch", fetchMock);
	fetchMock.mockClear();
	setCatalogueForTest(catalogueWithCosmetics());
	setShopBackend(shopMock);
	storeShop.reset();
	storeCosmetics.reset();

	shopMock.owned = new Set([...STARTERS, "uni:eyes_wide", ...COSMETIC_IDS]);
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
	vi.unstubAllGlobals();
	vi.restoreAllMocks();
});

describe("CustomisationScreen", () => {
	it("renders the live avatar preview", () => {
		const { container } = render(CustomisationScreen);
		flushSync();

		expect(screen.getByRole("region", { name: "Preview" })).toBeInTheDocument();
		expect(container.querySelector(".avatar-stage")).not.toBeNull();
	});

	it("lists every category exactly once", () => {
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
			"Sets",
			"Table",
			"Rules"
		]) {
			expect(screen.getAllByRole("button", { name: label })).toHaveLength(1);
		}
		expect(container.querySelectorAll("[data-category]")).toHaveLength(10);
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

	it("equips a table cosmetic through the cosmetics endpoint", async () => {
		const { container } = render(CustomisationScreen);
		flushSync();

		await fireEvent.click(screen.getByRole("button", { name: "Table" }));
		flushSync();

		const cardFaceGroup = container.querySelector<HTMLElement>('[data-table-slot="card_face"]');
		if (!cardFaceGroup) throw new Error("no card face group");
		const equip = within(cardFaceGroup).getByRole("button", { name: "Equip" });
		await fireEvent.click(equip);

		await vi.waitFor(() =>
			expect(fetchMock).toHaveBeenCalledWith(
				"/cosmetics/me",
				expect.objectContaining({
					method: "PUT",
					body: JSON.stringify({ slot: "card_face", item: "uni:card_face_midnight" })
				})
			)
		);
	});

	it("links an unowned rule set to the Shop", async () => {
		const { container } = render(CustomisationScreen);
		flushSync();

		await fireEvent.click(screen.getByRole("button", { name: "Rules" }));
		flushSync();

		const link = within(content(container)).getAllByRole("link", { name: "Shop" })[0];
		expect(link).toHaveAttribute("href", "/shop");

		await fireEvent.click(link);
		expect(storeNavigation.goto).toHaveBeenCalledWith("shop");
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

	it("shows a divider before the Table and Rules categories", () => {
		const { container } = render(CustomisationScreen);
		flushSync();

		expect(container.querySelector(".customisation-divider")).not.toBeNull();
	});
});
