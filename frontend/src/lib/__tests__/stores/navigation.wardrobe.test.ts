import { describe, it, expect, vi, beforeEach } from "vitest";

vi.mock("$lib/stores/analytics.svelte", () => ({ storeAnalytics: { track: vi.fn() } }));
vi.mock("$lib/stores/ws.svelte", () => ({ ws: { onOpen: vi.fn() } }));
vi.mock("$lib/stores/game.svelte", () => ({ storeGame: { state: null, returnToLobby: vi.fn() } }));
vi.mock("$lib/stores/lobby.svelte", () => ({
	storeLobby: {
		get isInLobby() {
			return false;
		},
		leave: vi.fn()
	}
}));

const authState = vi.hoisted(() => ({ isLoggedIn: false, isGuest: false }));
vi.mock("$lib/stores/auth.svelte", () => ({
	storeAuth: {
		get isLoggedIn() {
			return authState.isLoggedIn;
		},
		get isGuest() {
			return authState.isGuest;
		}
	}
}));

import { StoreNavigation, screenForPath } from "$lib/stores/navigation.svelte";
import { storeShopSpace } from "$lib/stores/shopSpace.svelte";

describe("wardrobe navigation", () => {
	beforeEach(() => {
		authState.isLoggedIn = false;
		authState.isGuest = false;
		window.localStorage.clear();
		window.history.replaceState(null, "", "/");
	});

	it("redirects the old /wardrobe entry to collection", () => {
		expect(screenForPath("/wardrobe")).toBe("collection");
	});

	it("sends the wardrobe screen id to collection for a logged-in account", () => {
		authState.isLoggedIn = true;
		const nav = new StoreNavigation();

		expect(nav.goto("wardrobe")).toBe(true);
		expect(nav.current).toBe("collection");
	});

	it("sends a guest to collection, whose Avatar section shows the register prompt", () => {
		authState.isGuest = true;
		const nav = new StoreNavigation();

		expect(nav.goto("wardrobe")).toBe(true);
		expect(nav.current).toBe("collection");
	});

	it("refuses the wardrobe when neither logged in nor guest", () => {
		const nav = new StoreNavigation();

		expect(nav.goto("wardrobe")).toBe(false);
		expect(nav.current).toBe("main");
	});

	it("opens the wardrobe as the collection's Avatar section on the asked slot", () => {
		authState.isLoggedIn = true;
		storeShopSpace.section = "cards";
		const nav = new StoreNavigation();

		expect(nav.openWardrobe("eyes")).toBe(true);

		expect(nav.current).toBe("collection");
		expect(storeShopSpace.section).toBe("avatar");
		expect(nav.consumeWardrobeSlot()).toBe("eyes");
		expect(nav.consumeWardrobeSlot()).toBeNull();
	});

	it("opens the wardrobe on the slot list when no slot is asked for", () => {
		authState.isLoggedIn = true;
		const nav = new StoreNavigation();

		nav.openWardrobe();

		expect(nav.current).toBe("collection");
		expect(nav.consumeWardrobeSlot()).toBeNull();
	});

	it("opens the Avatar section for the wardrobe screen id", () => {
		authState.isLoggedIn = true;
		storeShopSpace.section = "rules";
		const nav = new StoreNavigation();

		nav.goto("wardrobe");

		expect(nav.current).toBe("collection");
		expect(storeShopSpace.section).toBe("avatar");
	});

	it("counts each wardrobe request, also for the same slot on the open screen", () => {
		authState.isLoggedIn = true;
		const nav = new StoreNavigation();
		const before = nav.wardrobeRequest;

		nav.openWardrobe("eyes");
		nav.openWardrobe("eyes");
		nav.openWardrobe(null);

		expect(nav.wardrobeRequest).toBe(before + 3);
		expect(nav.current).toBe("collection");
		expect(nav.consumeWardrobeSlot()).toBeNull();
	});

	it("changes no collection state when a leave guard refuses the wardrobe", () => {
		authState.isLoggedIn = true;
		storeShopSpace.section = "cards";
		const nav = new StoreNavigation();
		nav.consumeWardrobeSlot();
		const before = nav.wardrobeRequest;
		nav.setLeaveGuard(() => false);

		expect(nav.openWardrobe("eyes")).toBe(false);
		expect(nav.goto("wardrobe")).toBe(false);

		expect(nav.current).toBe("main");
		expect(storeShopSpace.section).toBe("cards");
		expect(nav.wardrobeRequest).toBe(before);
		expect(nav.consumeWardrobeSlot()).toBeNull();
	});

	it("keeps the section when the wardrobe screen guard refuses a history entry", () => {
		storeShopSpace.section = "board";
		const nav = new StoreNavigation();

		window.dispatchEvent(
			new PopStateEvent("popstate", {
				state: { screen: "wardrobe", authModalOpen: false, authTab: "login", settingsOpen: false }
			})
		);

		expect(nav.current).toBe("main");
		expect(storeShopSpace.section).toBe("board");
	});

	it("restores an old wardrobe history entry as collection", () => {
		authState.isLoggedIn = true;
		storeShopSpace.section = "board";
		const nav = new StoreNavigation();

		window.dispatchEvent(
			new PopStateEvent("popstate", {
				state: { screen: "wardrobe", authModalOpen: false, authTab: "login", settingsOpen: false }
			})
		);

		expect(nav.current).toBe("collection");
		expect(storeShopSpace.section).toBe("avatar");
	});

	it("lands a cold load of /wardrobe on collection once the session resolves", () => {
		const nav = new StoreNavigation("/wardrobe");
		// The collection guard fails at construction: auth is not restored yet.
		expect(nav.current).toBe("main");
		expect(nav.initialScreen).toBe("collection");

		authState.isLoggedIn = true;
		nav.applyInitialScreen();

		expect(nav.current).toBe("collection");
	});

	it("lands a guest who cold loads /wardrobe on collection", () => {
		const nav = new StoreNavigation("/wardrobe");
		authState.isGuest = true;
		nav.applyInitialScreen();

		expect(nav.current).toBe("collection");
	});

	it("keeps an anonymous cold load of /wardrobe on home", () => {
		const nav = new StoreNavigation("/wardrobe");
		nav.applyInitialScreen();

		expect(nav.current).toBe("main");
	});
});
