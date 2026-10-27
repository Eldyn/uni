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

import { StoreNavigation, pathForScreen, screenForPath } from "$lib/stores/navigation.svelte";

describe("wardrobe navigation", () => {
	beforeEach(() => {
		authState.isLoggedIn = false;
		authState.isGuest = false;
		window.localStorage.clear();
		window.history.replaceState(null, "", "/");
	});

	it("keeps the wardrobe editor reachable in-app at /wardrobe", () => {
		expect(pathForScreen("wardrobe")).toBe("/wardrobe");
	});

	it("redirects the old /wardrobe entry to collection", () => {
		expect(screenForPath("/wardrobe")).toBe("collection");
	});

	it("reaches the wardrobe editor for a logged-in account", () => {
		authState.isLoggedIn = true;
		const nav = new StoreNavigation();

		expect(nav.goto("wardrobe")).toBe(true);
		expect(nav.current).toBe("wardrobe");
	});

	it("reaches the wardrobe editor for a guest, whose screen shows the register prompt", () => {
		authState.isGuest = true;
		const nav = new StoreNavigation();

		expect(nav.goto("wardrobe")).toBe(true);
		expect(nav.current).toBe("wardrobe");
	});

	it("refuses the wardrobe editor when neither logged in nor guest", () => {
		const nav = new StoreNavigation();

		expect(nav.goto("wardrobe")).toBe(false);
		expect(nav.current).not.toBe("wardrobe");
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
