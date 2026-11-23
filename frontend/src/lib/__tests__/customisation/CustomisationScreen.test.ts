// My Collection is a switch over the collection sections: the Avatar section
// is the wardrobe, cards, board, background and rules list their owned and
// unowned items with an action bar, and the sections not built yet say they
// are coming soon.
// The nav context's Back leaves an open avatar slot before it leaves the
// screen.

import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import { cleanup, fireEvent, render, screen, waitFor, within } from "@testing-library/svelte";
import { flushSync } from "svelte";
import MockThrelte from "$lib/__tests__/components/MockThrelte.svelte";
import CustomisationScreen from "$components/customisation/CustomisationScreen.svelte";
import { stageProbe } from "$lib/__tests__/shop/stageProbe";
import screenSource from "../../components/customisation/CustomisationScreen.svelte?raw";
import { setCatalogueForTest } from "$lib/avatar/catalogue";
import { setShopBackend, storeShop } from "$lib/stores/shop.svelte";
import { avatarFixture, FIXTURE_BOB } from "$lib/__tests__/avatar/avatarFixture";
import type { Catalogue, CatalogueItem, CosmeticSlot } from "$lib/avatar/types";
import { setRuleCatalogueForTest, type RuleSetItem } from "$lib/shop/rules";
import { storeNavContext } from "$stores/navContext.svelte";
import { storeShopSpace, type CollectionSection } from "$stores/shopSpace.svelte";
import {
	collectionNavigationMock as storeNavigation,
	resetCollectionNavigation
} from "$lib/__tests__/helpers/collectionNavigation.svelte";

vi.mock("@threlte/core", () => ({
	Canvas: MockThrelte,
	T: new Proxy({}, { get: () => MockThrelte })
}));

const { storeAuth } = vi.hoisted(() => ({
	storeAuth: { isLoggedIn: true, isGuest: false }
}));

const { storeAvatar } = vi.hoisted(() => ({
	storeAvatar: { loadout: null, status: "idle", fetchMine: vi.fn(), save: vi.fn() }
}));

const { storeCosmetics } = vi.hoisted(() => ({
	storeCosmetics: {
		slots: { card_face: null, card_back: null, playmat: null, background: null } as Record<
			string,
			string | null
		>,
		equip: vi.fn(),
		unequip: vi.fn()
	}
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
vi.mock("$stores/navigation.svelte", async () => {
	const { collectionNavigationMock } =
		await import("$lib/__tests__/helpers/collectionNavigation.svelte");
	return { storeNavigation: collectionNavigationMock };
});
vi.mock("$stores/cosmetics.svelte", () => ({ storeCosmetics }));
vi.mock("$lib/avatar/useBakedAvatar.svelte", () => ({
	createBakedAvatar: () => ({
		get url() {
			return null;
		},
		set: vi.fn(),
		destroy: vi.fn()
	})
}));
vi.mock("$components/shop/GamePreviewStage.svelte", async () => {
	const { default: stage } = await import("$lib/__tests__/shop/MockGamePreviewStage.svelte");
	return { default: stage };
});
vi.mock("$lib/avatar/artBoundsLoader", () => ({
	loadItemArtBounds: () => Promise.resolve(null)
}));

const STARTERS = ["uni:round", "uni:eyes_dot", "uni:mouth_smile"];

const FACE_ID = "uni:card_face_midnight";
const BACK_ID = "uni:card_back_stars";
const MAT_ID = "uni:playmat_dusk";
const BACKDROP_ID = "uni:backdrop_midnight";
const BACKDROP_SKY_ID = "uni:backdrop_dusk_sky";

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
		cosmetic(FACE_ID, "card_face", "Midnight", "cards/skins/midnight"),
		cosmetic(BACK_ID, "card_back", "Stars", "cards/backs/stars.png"),
		cosmetic(MAT_ID, "playmat", "Dusk", "playmat/dusk.png"),
		cosmetic(BACKDROP_ID, "background", "Midnight", "backdrops/midnight.png"),
		cosmetic(BACKDROP_SKY_ID, "background", "Dusk Sky", "backdrops/dusk_sky.png")
	);
	return catalogue;
}

const PARTY: RuleSetItem = {
	id: "uni:rules_party",
	name: "Party",
	mods: ["progressive", "seven_zero"],
	requires_mods: [],
	rarity: "rare",
	price: 250,
	starter: false,
	hidden: false,
	unlisted: false,
	order: 10
};

function tile(container: HTMLElement, id: string): HTMLElement {
	const found = container.querySelector<HTMLElement>(`.collection-tile[data-item-id="${id}"]`);
	if (!found) throw new Error(`no tile for ${id}`);
	return found;
}

function avatarView(container: HTMLElement): string | undefined {
	return container.querySelector<HTMLElement>(".avatar-section")?.dataset.slot;
}

function renderSection(section: CollectionSection) {
	storeShopSpace.section = section;
	const result = render(CustomisationScreen);
	flushSync();
	return result;
}

beforeEach(() => {
	vi.spyOn(HTMLCanvasElement.prototype, "getContext").mockReturnValue(null);
	setCatalogueForTest(catalogueWithCosmetics());
	setRuleCatalogueForTest({ official: [], items: [PARTY] });
	setShopBackend(shopMock);
	storeShop.reset();

	shopMock.owned = new Set([...STARTERS, FACE_ID]);
	shopMock.balance = 1500;
	shopMock.buy.mockReset();
	shopMock.fetchMine.mockReset();
	shopMock.fetchMine.mockResolvedValue(undefined);
	shopMock.popular.mockResolvedValue({ ok: true, items: [] });

	storeAuth.isLoggedIn = true;
	storeAuth.isGuest = false;
	storeAvatar.loadout = null;
	storeAvatar.status = "idle";
	storeAvatar.fetchMine.mockResolvedValue(undefined);
	storeAvatar.save.mockReset();
	storeAvatar.save.mockResolvedValue({ ok: true });

	storeCosmetics.slots = { card_face: null, card_back: null, playmat: null, background: null };
	storeCosmetics.equip.mockReset();
	storeCosmetics.equip.mockResolvedValue({ ok: true });
	storeCosmetics.unequip.mockReset();
	storeCosmetics.unequip.mockResolvedValue({ ok: true });

	resetCollectionNavigation();
	stageProbe.reset();

	storeShopSpace.section = "avatar";
	storeNavContext.current = undefined;
});

afterEach(() => {
	cleanup();
	vi.restoreAllMocks();
});

describe("CustomisationScreen sections", () => {
	it("renders the Avatar section on its slot list", () => {
		const { container } = renderSection("avatar");

		expect(avatarView(container)).toBe("list");
		expect(container.querySelector(".type-section")).toBeNull();
	});

	it.each(["cards", "board", "background", "rules"] as const)(
		"renders the %s type section",
		(section) => {
			const { container } = renderSection(section);

			expect(container.querySelector(`.type-section[data-section="${section}"]`)).not.toBeNull();
			expect(container.querySelector(".avatar-section")).toBeNull();
		}
	);

	it("says the fx section is coming soon", () => {
		const { container } = renderSection("fx");

		expect(screen.getByText("Coming soon")).toBeInTheDocument();
		expect(container.querySelector(".avatar-section")).toBeNull();
		expect(container.querySelector(".type-section")).toBeNull();
		expect(container.querySelector(".palette-section")).toBeNull();
	});

	it("renders the Palettes section instead of Coming soon", () => {
		const { container } = renderSection("palettes");

		expect(container.querySelector(".palette-section")).not.toBeNull();
		expect(container.querySelector('.palette-tile[data-palette-id="uni:neon"]')).not.toBeNull();
		expect(screen.queryByText("Coming soon")).toBeNull();
	});

	it("has no old hub chrome", () => {
		const { container } = renderSection("avatar");

		expect(screen.queryByRole("button", { name: "SAVE" })).toBeNull();
		expect(container.querySelector("[data-category]")).toBeNull();
		expect(container.querySelector("[data-row]")).toBeNull();
	});

	it("opens the slot the wardrobe was asked for", () => {
		storeNavigation.openWardrobe("eyes");
		const { container } = renderSection("avatar");

		expect(storeNavigation.consumeWardrobeSlot).toHaveBeenCalled();
		expect(avatarView(container)).toBe("eyes");
	});

	it("shows the register prompt to a guest in the Avatar section", () => {
		storeAuth.isLoggedIn = false;
		storeAuth.isGuest = true;
		const { container } = renderSection("avatar");

		expect(screen.getByText("Register to customise")).toBeInTheDocument();
		expect(container.querySelector(".avatar-section")).toBeNull();
	});

	it("reopens the wardrobe on the asked slot while the screen is open", () => {
		const { container } = renderSection("avatar");
		expect(avatarView(container)).toBe("list");

		storeNavigation.openWardrobe("mouth");
		flushSync();
		expect(avatarView(container)).toBe("mouth");

		storeNavigation.openWardrobe("mouth");
		flushSync();
		expect(avatarView(container)).toBe("mouth");

		storeNavigation.openWardrobe(null);
		flushSync();
		expect(avatarView(container)).toBe("list");
	});

	it("reopens the asked slot after the player left it in the section", async () => {
		storeNavigation.openWardrobe("eyes");
		const { container } = renderSection("avatar");
		const back = container.querySelector<HTMLElement>(".slot-back");
		if (!back) throw new Error("no slot back button");
		await fireEvent.click(back);
		flushSync();
		expect(avatarView(container)).toBe("list");

		storeNavigation.openWardrobe("eyes");
		flushSync();

		expect(avatarView(container)).toBe("eyes");
	});

	it("renders the other sections for a guest without a crash", () => {
		storeAuth.isLoggedIn = false;
		storeAuth.isGuest = true;
		shopMock.owned = new Set();
		const { container } = renderSection("cards");

		expect(container.querySelector('.type-section[data-section="cards"]')).not.toBeNull();
	});
});

function defaultTile(container: HTMLElement, slot: CosmeticSlot): HTMLElement {
	const found = container.querySelector<HTMLElement>(
		`.default-tile[data-item-id="default:${slot}"]`
	);
	if (!found) throw new Error(`no default tile for ${slot}`);
	return found;
}

describe("CustomisationScreen unsaved colours", () => {
	it("asks before another section replaces the wardrobe with unsaved colours", async () => {
		storeNavigation.openWardrobe("shape");
		const { container } = renderSection("avatar");
		const green = container.querySelector<HTMLElement>(
			'.colour-swatch[data-swatch-id="basic:green"]'
		);
		if (!green) throw new Error("no green swatch");
		await fireEvent.click(green);
		flushSync();

		storeNavContext.current?.onSelect("cards");
		flushSync();

		expect(storeShopSpace.section).toBe("avatar");
		const dialog = screen.getByRole("dialog", { name: "Unsaved colours" });
		await fireEvent.click(within(dialog).getByRole("button", { name: "Discard" }));
		flushSync();

		expect(storeShopSpace.section).toBe("cards");
		expect(storeAvatar.save).not.toHaveBeenCalled();
	});

	it("switches section at once while nothing is unsaved", () => {
		renderSection("avatar");

		storeNavContext.current?.onSelect("board");
		flushSync();

		expect(storeShopSpace.section).toBe("board");
		expect(screen.queryByRole("dialog")).toBeNull();
	});
});

describe("CustomisationScreen Default entries", () => {
	it("marks the Default background equipped while no background is equipped", () => {
		const { container } = renderSection("background");

		expect(defaultTile(container, "background").dataset.equipped).toBe("true");
	});

	it("previews the standard look and equips it to clear the slot", async () => {
		shopMock.owned = new Set([...STARTERS, BACKDROP_SKY_ID]);
		storeCosmetics.slots = {
			card_face: null,
			card_back: null,
			playmat: null,
			background: BACKDROP_SKY_ID
		};
		const { container } = renderSection("background");
		expect(defaultTile(container, "background").dataset.equipped).toBe("false");

		await fireEvent.click(defaultTile(container, "background"));
		flushSync();

		await waitFor(() => expect(stageProbe.live).toHaveLength(1));
		expect(stageProbe.latest?.override).toEqual({ background: null });
		expect(storeCosmetics.unequip).not.toHaveBeenCalled();
		expect(container.querySelector(".action-name")).toHaveTextContent("Default");
		expect(screen.queryByRole("button", { name: /^Buy/ })).toBeNull();

		await fireEvent.click(screen.getByRole("button", { name: "Equip" }));

		expect(storeCosmetics.unequip).toHaveBeenCalledWith("background");
		expect(storeCosmetics.equip).not.toHaveBeenCalled();
	});

	it("shows Equipped for the Default card back while the slot is empty", async () => {
		storeCosmetics.slots = { card_face: FACE_ID, card_back: null, playmat: null, background: null };
		const { container } = renderSection("cards");

		await fireEvent.click(defaultTile(container, "card_back"));
		flushSync();

		expect(screen.getByRole("button", { name: "Equipped" })).toBeDisabled();
	});

	it("shows the base card art as the poster of the Default card face", async () => {
		storeCosmetics.slots = { card_face: FACE_ID, card_back: null, playmat: null, background: null };
		const { container } = renderSection("cards");

		await fireEvent.click(defaultTile(container, "card_face"));
		flushSync();

		await waitFor(() => expect(stageProbe.live).toHaveLength(1));
		expect(stageProbe.latest?.override).toEqual({ card_face: null });
		expect(stageProbe.latest?.posterUrl).toBe("/assets/cards/7.png");
	});

	it("shows an inline error when clearing the slot fails", async () => {
		storeCosmetics.slots = { card_face: FACE_ID, card_back: null, playmat: null, background: null };
		storeCosmetics.unequip.mockResolvedValue({ ok: false, code: "network" });
		const { container } = renderSection("cards");

		await fireEvent.click(defaultTile(container, "card_face"));
		flushSync();
		await fireEvent.click(screen.getByRole("button", { name: "Equip" }));

		expect(await screen.findByRole("alert")).toBeInTheDocument();
	});

	it("sends a guest to register from a Default tile", async () => {
		storeAuth.isLoggedIn = false;
		storeAuth.isGuest = true;
		const { container } = renderSection("board");

		await fireEvent.click(defaultTile(container, "playmat"));
		flushSync();

		expect(screen.getByRole("button", { name: "Register" })).toBeInTheDocument();
		expect(screen.queryByRole("button", { name: "Equip" })).toBeNull();
	});
});

describe("CustomisationScreen table items", () => {
	it("sends a guest to register instead of equipping an owned item", async () => {
		storeAuth.isLoggedIn = false;
		storeAuth.isGuest = true;
		const { container } = renderSection("cards");

		await fireEvent.click(tile(container, FACE_ID));
		flushSync();

		expect(screen.queryByRole("button", { name: "Equip" })).toBeNull();
		expect(screen.getByText("Register to customise")).toBeInTheDocument();
		await fireEvent.click(screen.getByRole("button", { name: "Register" }));

		expect(storeNavigation.gotoAuth).toHaveBeenCalledWith("register");
		expect(storeCosmetics.equip).not.toHaveBeenCalled();
	});

	it("equips an owned card face from the action bar", async () => {
		const { container } = renderSection("cards");

		await fireEvent.click(tile(container, FACE_ID));
		flushSync();
		await fireEvent.click(screen.getByRole("button", { name: "Equip" }));

		expect(storeCosmetics.equip).toHaveBeenCalledWith("card_face", FACE_ID);
	});

	it("marks the tile and shows Equipped for the equipped card face", async () => {
		storeCosmetics.slots = { card_face: FACE_ID, card_back: null, playmat: null, background: null };
		const { container } = renderSection("cards");

		await fireEvent.click(tile(container, FACE_ID));
		flushSync();

		expect(screen.getByRole("button", { name: "Equipped" })).toBeDisabled();
		expect(screen.queryByRole("button", { name: "Equip" })).toBeNull();
	});

	it("equips an owned playmat in the board section", async () => {
		shopMock.owned = new Set([...STARTERS, MAT_ID]);
		const { container } = renderSection("board");

		await fireEvent.click(tile(container, MAT_ID));
		flushSync();
		await fireEvent.click(screen.getByRole("button", { name: "Equip" }));

		expect(storeCosmetics.equip).toHaveBeenCalledWith("playmat", MAT_ID);
	});

	it("lists the background items without an empty prompt while the Default is owned", () => {
		const { container } = renderSection("background");

		const section = container.querySelector<HTMLElement>(
			'.type-section[data-section="background"]'
		);
		expect(section).not.toBeNull();
		expect(tile(container, BACKDROP_ID)).toBeTruthy();
		expect(tile(container, BACKDROP_SKY_ID)).toBeTruthy();
		expect(container.querySelector(`.collection-tile[data-item-id="${MAT_ID}"]`)).toBeNull();
		expect(screen.queryByText("Nothing yet.")).toBeNull();
		expect(screen.queryByRole("button", { name: /Browse Shop/ })).toBeNull();
	});

	it("equips an owned background in the background section", async () => {
		shopMock.owned = new Set([...STARTERS, BACKDROP_ID]);
		const { container } = renderSection("background");

		await fireEvent.click(tile(container, BACKDROP_ID));
		flushSync();
		await fireEvent.click(screen.getByRole("button", { name: "Equip" }));

		expect(storeCosmetics.equip).toHaveBeenCalledWith("background", BACKDROP_ID);
	});

	it("shows Equipped for the equipped background", async () => {
		shopMock.owned = new Set([...STARTERS, BACKDROP_ID]);
		storeCosmetics.slots = {
			card_face: null,
			card_back: null,
			playmat: null,
			background: BACKDROP_ID
		};
		const { container } = renderSection("background");

		await fireEvent.click(tile(container, BACKDROP_ID));
		flushSync();

		expect(screen.getByRole("button", { name: "Equipped" })).toBeDisabled();
	});

	it("offers Buy with the price for an unowned background", async () => {
		const { container } = renderSection("background");

		await fireEvent.click(tile(container, BACKDROP_SKY_ID));
		flushSync();

		expect(screen.getByRole("button", { name: /^Buy/ })).toHaveTextContent("400");
	});

	it("shows an inline error when the equip fails", async () => {
		storeCosmetics.equip.mockResolvedValue({ ok: false, code: "network" });
		const { container } = renderSection("cards");

		await fireEvent.click(tile(container, FACE_ID));
		flushSync();
		await fireEvent.click(screen.getByRole("button", { name: "Equip" }));

		expect(await screen.findByRole("alert")).toBeInTheDocument();
	});

	it("opens the purchase modal for an unowned card back and owns it after the buy", async () => {
		shopMock.buy.mockImplementation(async (id: string) => {
			shopMock.owned = new Set([...shopMock.owned, id]);
			shopMock.balance = 1100;
			return { ok: true, balance: 1100 };
		});
		const { container } = renderSection("cards");

		await fireEvent.click(tile(container, BACK_ID));
		flushSync();
		const buy = screen.getByRole("button", { name: /^Buy/ });
		expect(buy).toHaveTextContent("400");
		await fireEvent.click(buy);
		flushSync();

		const confirm = container.ownerDocument.querySelector<HTMLElement>("[data-purchase-confirm]");
		if (!confirm) throw new Error("no purchase modal");
		await fireEvent.click(confirm);

		await vi.waitFor(() => expect(shopMock.buy).toHaveBeenCalledWith(BACK_ID, expect.any(Number)));
		await vi.waitFor(() =>
			expect(container.ownerDocument.querySelector("[data-purchase-confirm]")).toBeNull()
		);
		expect(screen.getByRole("button", { name: "Equip" })).toBeInTheDocument();
	});

	it("shows an owned rule set's name and mods with no action", async () => {
		shopMock.owned = new Set([...STARTERS, FACE_ID, PARTY.id]);
		const { container } = renderSection("rules");

		const card = container.querySelector<HTMLElement>(`[data-item-id="${PARTY.id}"]`);
		if (!card) throw new Error("no rule set card");
		await fireEvent.click(card);
		flushSync();

		const info = container.querySelector<HTMLElement>(".collection-action");
		if (!info) throw new Error("no action bar");
		expect(info).toHaveTextContent("Party");
		expect(info).toHaveTextContent("Progressive");
		expect(info).toHaveTextContent("Seven-Zero");
		expect(info.querySelector("button")).toBeNull();
	});

	it("buys an unowned rule set from its action bar", async () => {
		shopMock.buy.mockImplementation(async (id: string) => {
			shopMock.owned = new Set([...shopMock.owned, id]);
			return { ok: true, balance: 1250 };
		});
		const { container } = renderSection("rules");

		await fireEvent.click(container.querySelector<HTMLElement>(`[data-item-id="${PARTY.id}"]`)!);
		flushSync();
		const buy = screen.getByRole("button", { name: /^Buy/ });
		expect(buy).toHaveTextContent("250");
		await fireEvent.click(buy);
		flushSync();

		const confirm = container.ownerDocument.querySelector<HTMLElement>("[data-purchase-confirm]");
		if (!confirm) throw new Error("no purchase modal");
		await fireEvent.click(confirm);

		await vi.waitFor(() => expect(shopMock.buy).toHaveBeenCalledWith(PARTY.id, expect.any(Number)));
		await vi.waitFor(() =>
			expect(container.ownerDocument.querySelector("[data-purchase-confirm]")).toBeNull()
		);
		expect(screen.queryByRole("button", { name: /^Buy/ })).toBeNull();
	});
});

describe("CustomisationScreen game preview", () => {
	async function pick(container: HTMLElement, id: string): Promise<void> {
		await fireEvent.click(tile(container, id));
		flushSync();
	}

	function stageCount(container: HTMLElement): number {
		return container.querySelectorAll(".game-preview-stage").length;
	}

	it("shows no stage before a tile is picked", () => {
		const { container } = renderSection("cards");

		expect(container.querySelector(".collection-preview")).toBeNull();
		expect(stageProbe.mounts).toBe(0);
	});

	it("previews the picked card face in the game", async () => {
		const { container } = renderSection("cards");
		await pick(container, FACE_ID);

		await waitFor(() => expect(stageProbe.live).toHaveLength(1));
		expect(stageProbe.latest?.override).toEqual({ card_face: FACE_ID });
		expect(stageProbe.latest?.posterUrl).toBe("/assets/cards/skins/midnight/7.png");
		expect(stageProbe.latest?.label).toBe("Midnight, in game");
	});

	it("shows every face of the picked card face in the Art view", async () => {
		const { container } = renderSection("cards");
		await pick(container, FACE_ID);
		await waitFor(() => expect(stageProbe.live).toHaveLength(1));

		// INFO: jsdom cannot resolve the computed styles of the card layers;
		//       `hidden: true` skips its accessibility pass.
		await fireEvent.click(screen.getByRole("radio", { name: "Art" }));

		expect(stageProbe.live).toHaveLength(0);
		expect(screen.getByRole("img", { name: "Midnight, 7", hidden: true })).toBeInTheDocument();
		expect(
			within(container).getAllByRole("radio", {
				name: /^(\d|Skip|Reverse|\+2|Wild|\+4)$/,
				hidden: true
			})
		).toHaveLength(15);

		await fireEvent.click(screen.getByRole("radio", { name: "Game", hidden: true }));
		await waitFor(() => expect(stageProbe.live).toHaveLength(1));
	});

	it("shows the standard deck in the Art view of the Default card face", async () => {
		const { container } = renderSection("cards");
		await fireEvent.click(defaultTile(container, "card_face"));
		flushSync();

		// INFO: jsdom cannot resolve the computed styles of the card layers;
		//       `hidden: true` skips its accessibility pass.
		await fireEvent.click(screen.getByRole("radio", { name: "Art" }));

		expect(screen.getByRole("img", { name: "Default, 7", hidden: true })).toBeInTheDocument();
		expect(screen.getByRole("radio", { name: "Wild", hidden: true })).toBeInTheDocument();
	});

	it("offers no Art view for a card back", async () => {
		const { container } = renderSection("cards");
		await pick(container, BACK_ID);

		expect(screen.queryByRole("radio", { name: "Art" })).toBeNull();
	});

	it("switches the override between tiles without a remount", async () => {
		const { container } = renderSection("cards");
		await pick(container, FACE_ID);
		await waitFor(() => expect(stageProbe.live).toHaveLength(1));

		await pick(container, BACK_ID);

		expect(stageProbe.mounts).toBe(1);
		expect(stageProbe.live).toHaveLength(1);
		expect(stageProbe.latest?.override).toEqual({ card_back: BACK_ID });
		expect(stageCount(container)).toBe(1);
	});

	it.each([
		["board", MAT_ID, "playmat"],
		["background", BACKDROP_ID, "background"]
	] as const)("previews the picked %s item", async (section, id, slot) => {
		const { container } = renderSection(section);
		await pick(container, id);

		await waitFor(() => expect(stageProbe.live).toHaveLength(1));
		expect(stageProbe.latest?.override).toEqual({ [slot]: id });
	});

	it("puts the stage at the top of the action bar", async () => {
		const { container } = renderSection("board");
		await pick(container, MAT_ID);

		const action = container.querySelector(".collection-action");
		expect(action?.firstElementChild).toHaveClass("collection-preview");
		expect(action?.querySelector(".action-row")).toHaveTextContent("Dusk");
	});

	it("shows no stage for a rule set", async () => {
		const { container } = renderSection("rules");
		const card = container.querySelector<HTMLElement>(`[data-item-id="${PARTY.id}"]`);
		await fireEvent.click(card!);
		flushSync();

		expect(container.querySelector(".collection-preview")).toBeNull();
		expect(stageProbe.mounts).toBe(0);
	});

	it("drops the stage when the section changes or the screen closes", async () => {
		const { container, unmount } = renderSection("cards");
		await pick(container, FACE_ID);
		await waitFor(() => expect(stageProbe.live).toHaveLength(1));

		storeNavContext.current?.onSelect("board");
		flushSync();
		expect(stageProbe.live).toHaveLength(0);

		await pick(container, MAT_ID);
		await waitFor(() => expect(stageProbe.live).toHaveLength(1));
		unmount();
		expect(stageProbe.live).toHaveLength(0);
	});

	it("lays the stage out with container queries, frameless", () => {
		expect(screenSource).toMatch(/container-name:\s*collection-body/);
		expect(screenSource).toMatch(/@container collection-body/);
		const table = screenSource.match(/\.collection-table\s*\{([^}]*)\}/)?.[1] ?? "";
		expect(table).not.toMatch(/container-/);
		const rule = screenSource.match(/\.collection-preview\s*\{([^}]*)\}/)?.[1] ?? "";
		expect(rule).not.toMatch(/border|box-shadow|background/);
	});
});

describe("CustomisationScreen palettes", () => {
	it("buys a picked palette through the palette purchase modal", async () => {
		shopMock.buy.mockImplementation(async (id: string) => {
			shopMock.owned = new Set([...shopMock.owned, id]);
			return { ok: true, balance: 1250 };
		});
		const { container } = renderSection("palettes");

		await fireEvent.click(
			container.querySelector<HTMLElement>('.palette-tile[data-palette-id="uni:neon"]')!
		);
		flushSync();
		const buy = screen.getByRole("button", { name: /^Buy/ });
		expect(buy).toHaveTextContent("250");
		await fireEvent.click(buy);
		flushSync();

		const modal = container.ownerDocument.querySelector<HTMLElement>(".palette-summary");
		expect(modal).toHaveTextContent("Neon");
		const confirm = container.ownerDocument.querySelector<HTMLElement>("[data-purchase-confirm]");
		if (!confirm) throw new Error("no purchase modal");
		await fireEvent.click(confirm);

		await vi.waitFor(() =>
			expect(shopMock.buy).toHaveBeenCalledWith("uni:neon", expect.any(Number))
		);
		await vi.waitFor(() =>
			expect(container.ownerDocument.querySelector("[data-purchase-confirm]")).toBeNull()
		);
		expect(screen.getByRole("button", { name: "Owned" })).toBeDisabled();
		expect(
			container.querySelector('.palette-tile[data-palette-id="uni:neon"][data-state="owned"]')
		).not.toBeNull();
	});

	it("sends a guest's palette Buy to register", async () => {
		storeAuth.isLoggedIn = false;
		storeAuth.isGuest = true;
		shopMock.owned = new Set();
		const { container } = renderSection("palettes");

		await fireEvent.click(
			container.querySelector<HTMLElement>('.palette-tile[data-palette-id="uni:neon"]')!
		);
		flushSync();
		await fireEvent.click(screen.getByRole("button", { name: /^Buy/ }));
		flushSync();
		const register = container.ownerDocument.querySelector<HTMLElement>("[data-purchase-confirm]");
		if (!register) throw new Error("no purchase modal");
		await fireEvent.click(register);

		expect(storeNavigation.gotoAuth).toHaveBeenCalledWith("register");
		expect(shopMock.buy).not.toHaveBeenCalled();
	});
});

describe("CustomisationScreen nav context", () => {
	const COLLECTION_SECTION_IDS = [
		"avatar",
		"cards",
		"board",
		"rules",
		"background",
		"palettes",
		"fx"
	];

	beforeEach(() => {
		storeShopSpace.remember("shop");
	});

	it("registers the collection sections and remembers the collection tab on mount", () => {
		render(CustomisationScreen);
		flushSync();

		expect(storeNavContext.current?.items.map((item) => item.id)).toEqual(COLLECTION_SECTION_IDS);
		expect(storeNavContext.current?.activeId).toBe("avatar");
		expect(storeShopSpace.lastTab).toBe("collection");
	});

	it("selecting a section stores it, marks it active and renders it", () => {
		const { container } = render(CustomisationScreen);
		flushSync();

		storeNavContext.current?.onSelect("cards");
		flushSync();

		expect(storeShopSpace.section).toBe("cards");
		expect(storeNavContext.current?.activeId).toBe("cards");
		expect(container.querySelector('.type-section[data-section="cards"]')).not.toBeNull();
	});

	it("selecting a section leaves the open avatar slot", () => {
		storeNavigation.openWardrobe("eyes");
		const { container } = renderSection("avatar");
		expect(avatarView(container)).toBe("eyes");

		storeNavContext.current?.onSelect("cards");
		flushSync();
		storeNavContext.current?.onSelect("avatar");
		flushSync();

		expect(avatarView(container)).toBe("list");
	});

	it("selecting a section clears the selected tile", async () => {
		const { container } = renderSection("cards");
		await fireEvent.click(tile(container, FACE_ID));
		flushSync();
		expect(container.querySelector(".collection-action")).not.toBeNull();

		storeNavContext.current?.onSelect("board");
		flushSync();
		storeNavContext.current?.onSelect("cards");
		flushSync();

		expect(container.querySelector(".collection-action")).toBeNull();
	});

	it("selecting a section closes the purchase modal", async () => {
		const { container } = renderSection("cards");
		await fireEvent.click(tile(container, BACK_ID));
		flushSync();
		await fireEvent.click(screen.getByRole("button", { name: /^Buy/ }));
		flushSync();
		expect(container.ownerDocument.querySelector("[data-purchase-confirm]")).not.toBeNull();

		storeNavContext.current?.onSelect("board");
		flushSync();

		expect(container.ownerDocument.querySelector("[data-purchase-confirm]")).toBeNull();
		expect(container.querySelector(".collection-action")).toBeNull();
	});

	it("Back from a slot returns to the slot list, then leaves the screen", () => {
		storeNavigation.openWardrobe("eyes");
		const { container } = renderSection("avatar");

		storeNavContext.current?.onBack();
		flushSync();

		expect(avatarView(container)).toBe("list");
		expect(storeNavigation.back).not.toHaveBeenCalled();

		storeNavContext.current?.onBack();

		expect(storeNavigation.back).toHaveBeenCalledOnce();
	});

	it("Back from a slot opened in the section also returns to the list", async () => {
		const { container } = renderSection("avatar");
		const eyes = container.querySelector<HTMLElement>('.slot-row[data-slot="eyes"]');
		if (!eyes) throw new Error("no eyes row");
		await fireEvent.click(eyes);
		flushSync();
		expect(avatarView(container)).toBe("eyes");

		storeNavContext.current?.onBack();
		flushSync();

		expect(avatarView(container)).toBe("list");
		expect(storeNavigation.back).not.toHaveBeenCalled();
	});

	it("Back closes a type section's purchase modal before it leaves", async () => {
		const { container } = renderSection("cards");
		await fireEvent.click(tile(container, BACK_ID));
		flushSync();
		await fireEvent.click(screen.getByRole("button", { name: /^Buy/ }));
		flushSync();

		storeNavContext.current?.onBack();
		flushSync();

		expect(container.ownerDocument.querySelector("[data-purchase-confirm]")).toBeNull();
		expect(storeNavigation.back).not.toHaveBeenCalled();

		storeNavContext.current?.onBack();
		expect(storeNavigation.back).toHaveBeenCalledOnce();
	});

	it("Back closes the palette purchase modal before it leaves", async () => {
		const { container } = renderSection("palettes");
		await fireEvent.click(
			container.querySelector<HTMLElement>('.palette-tile[data-palette-id="uni:neon"]')!
		);
		flushSync();
		await fireEvent.click(screen.getByRole("button", { name: /^Buy/ }));
		flushSync();
		expect(container.ownerDocument.querySelector("[data-purchase-confirm]")).not.toBeNull();

		storeNavContext.current?.onBack();
		flushSync();

		expect(container.ownerDocument.querySelector("[data-purchase-confirm]")).toBeNull();
		expect(storeNavigation.back).not.toHaveBeenCalled();

		storeNavContext.current?.onBack();
		expect(storeNavigation.back).toHaveBeenCalledOnce();
	});

	it("Back closes the avatar Buy palette modal, then the slot, then the screen", async () => {
		storeNavigation.openWardrobe("shape");
		const { container } = renderSection("avatar");
		await fireEvent.click(container.querySelector<HTMLElement>('[data-palette-id="uni:neon"]')!);
		await fireEvent.click(container.querySelector<HTMLElement>('[data-swatch-id="uni:neon:hot"]')!);
		flushSync();
		await fireEvent.click(screen.getByRole("button", { name: /buy palette/i }));
		flushSync();
		expect(screen.getByRole("dialog")).toBeInTheDocument();

		storeNavContext.current?.onBack();
		flushSync();

		expect(screen.queryByRole("dialog")).toBeNull();
		expect(avatarView(container)).toBe("shape");

		storeNavContext.current?.onBack();
		flushSync();

		expect(avatarView(container)).toBe("list");
		expect(storeNavigation.back).not.toHaveBeenCalled();

		storeNavContext.current?.onBack();
		expect(storeNavigation.back).toHaveBeenCalledOnce();
	});

	it("goes back through the navigation store from a type section", () => {
		renderSection("cards");

		storeNavContext.current?.onBack();

		expect(storeNavigation.back).toHaveBeenCalledOnce();
	});

	it("clears the nav context on unmount", () => {
		const { unmount } = render(CustomisationScreen);
		flushSync();

		unmount();

		expect(storeNavContext.current).toBeUndefined();
	});
});

describe("CustomisationScreen styles", () => {
	function rule(selector: string): string {
		const escaped = selector.replace(/[.*+?^${}()|[\]\\]/g, "\\$&");
		return screenSource.match(new RegExp(`${escaped}\\s*\\{[^}]*\\}`))?.[0] ?? "";
	}

	it("draws Coming soon on a theme panel so it reads on the dark backdrop", () => {
		const comingSoon = rule(".collection-coming-soon");
		expect(comingSoon).toMatch(/background:\s*color-mix\(in srgb, var\(--surface\)/);
		expect(comingSoon).toMatch(/color:\s*var\(--text-h\)/);
	});

	it("keeps the action bar slightly translucent so the backdrop never shows a hole", () => {
		expect(rule(".collection-action")).toMatch(
			/background:\s*color-mix\(in srgb, var\(--surface\) 97%, transparent\)/
		);
	});

	it("fits the rarity pill to its label inside the pixel-bordered inset", () => {
		const pill = rule(".action-rarity");
		expect(pill).toMatch(/display:\s*inline-flex/);
		expect(pill).toMatch(/align-items:\s*center/);
		expect(pill).toMatch(/justify-content:\s*center/);
		expect(pill).toMatch(/line-height:\s*1;/);
		expect(pill).toMatch(/padding:\s*calc\([^;]*var\(--pc-width, 2px\)\)/);
		expect(pill).toMatch(/white-space:\s*nowrap/);
	});
});
