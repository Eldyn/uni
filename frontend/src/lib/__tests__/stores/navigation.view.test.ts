// A screen's own sub-view (a deck detail) sits on a history entry, so the
// back gesture closes it before it leaves the screen.

import { beforeEach, describe, expect, it, vi } from "vitest";

vi.mock("$lib/stores/analytics.svelte", () => ({ storeAnalytics: { track: vi.fn() } }));
vi.mock("$lib/stores/ws.svelte", () => ({ ws: { onOpen: vi.fn() } }));
vi.mock("$lib/stores/game.svelte", () => ({
	storeGame: { state: null, inMatch: false, returnToLobby: vi.fn(), quitMatch: vi.fn() }
}));
vi.mock("$lib/stores/lobby.svelte", () => ({ storeLobby: { isInLobby: false } }));
vi.mock("$lib/stores/auth.svelte", () => ({
	storeAuth: { isLoggedIn: true, isGuest: false }
}));

import { StoreNavigation } from "$lib/stores/navigation.svelte";

// jsdom dispatches popstate off a macrotask, and a single setTimeout(0) can
// still race it.
async function settle(): Promise<void> {
	await new Promise((resolve) => setTimeout(resolve, 0));
	await new Promise((resolve) => setTimeout(resolve, 0));
}

describe("in-screen views", () => {
	beforeEach(() => {
		window.localStorage.clear();
		window.history.replaceState(null, "", "/");
	});

	it("closes the open view on a back gesture and keeps the screen", async () => {
		const nav = new StoreNavigation("/decks");
		const restore = vi.fn();
		nav.setViewRestore(restore);
		nav.pushView("detail:1");

		window.history.back();
		await settle();

		expect(nav.current).toBe("decks");
		expect(restore).toHaveBeenLastCalledWith(null);
	});

	it("restores the view one entry below when views are nested", async () => {
		const nav = new StoreNavigation("/decks");
		const restore = vi.fn();
		nav.setViewRestore(restore);
		nav.pushView("detail:1");
		nav.pushView("edit:1");

		window.history.back();
		await settle();

		expect(nav.current).toBe("decks");
		expect(restore).toHaveBeenLastCalledWith("detail:1");
	});

	it("closeViews consumes every pushed entry", async () => {
		const nav = new StoreNavigation("/decks");
		const restore = vi.fn();
		nav.setViewRestore(restore);
		nav.pushView("detail:1");
		nav.pushView("edit:1");

		nav.closeViews();
		await settle();

		expect(nav.current).toBe("decks");
		expect(restore).toHaveBeenLastCalledWith(null);
	});

	it("replaceView swaps the open view without adding an entry", async () => {
		const nav = new StoreNavigation("/decks");
		const restore = vi.fn();
		nav.setViewRestore(restore);
		nav.pushView("edit:1");
		nav.replaceView("detail:1");

		window.history.back();
		await settle();

		expect(restore).toHaveBeenLastCalledWith(null);
	});

	it("keeps the view stack when Back returns from another screen onto a view entry", async () => {
		const nav = new StoreNavigation("/decks");
		nav.pushView("detail:5");
		nav.goto("shop");

		window.history.back();
		await settle();

		expect(nav.current).toBe("decks");
		expect(nav.currentView).toBe("detail:5");

		const restore = vi.fn();
		nav.setViewRestore(restore);
		window.history.back();
		await settle();

		expect(nav.current).toBe("decks");
		expect(restore).toHaveBeenLastCalledWith(null);
	});

	it("drops the view when the back gesture lands on another screen", async () => {
		const nav = new StoreNavigation("/decks");
		nav.goto("shop");
		const restore = vi.fn();
		nav.setViewRestore(restore);
		nav.pushView("detail:1");

		window.dispatchEvent(
			new PopStateEvent("popstate", {
				state: { screen: "main", authModalOpen: false, authTab: "login", settingsOpen: false }
			})
		);

		expect(nav.current).toBe("main");
		expect(restore).not.toHaveBeenCalled();
	});
});
