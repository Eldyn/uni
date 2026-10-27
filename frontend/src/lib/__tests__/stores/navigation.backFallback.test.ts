import { describe, it, expect, vi, beforeEach } from "vitest";
import { StoreNavigation } from "$lib/stores/navigation.svelte";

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
vi.mock("$lib/stores/auth.svelte", () => ({
	storeAuth: { isLoggedIn: true, isGuest: false }
}));

describe("StoreNavigation.back", () => {
	beforeEach(() => {
		window.localStorage.clear();
	});

	it("lands on main when the app has no earlier history entry", async () => {
		const nav = new StoreNavigation("/shop");
		expect(nav.current).toBe("shop");

		nav.back();

		await vi.waitFor(() => expect(nav.current).toBe("main"));
	});

	it("returns to the previous in-app screen when there is one", async () => {
		const nav = new StoreNavigation("/decks");
		nav.goto("shop");

		nav.back();

		await vi.waitFor(() => expect(nav.current).toBe("decks"));
	});

	it("still goes back through history after a reload above in-app entries", () => {
		const historyBack = vi.spyOn(window.history, "back").mockImplementation(() => {});
		window.history.replaceState(
			{ screen: "shop", authModalOpen: false, authTab: "login", settingsOpen: false, depth: 2 },
			"",
			"/shop"
		);
		const nav = new StoreNavigation("/shop");

		nav.back();

		expect(historyBack).toHaveBeenCalledOnce();
		expect(nav.current).toBe("shop");
		historyBack.mockRestore();
	});
});
