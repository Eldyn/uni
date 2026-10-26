import { describe, it, expect, vi, beforeEach } from "vitest";
import { StoreNavigation } from "$lib/stores/navigation.svelte";
import { storeAnalytics } from "$lib/stores/analytics.svelte";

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

type DepthState = { screen: string; depth: number };

describe("StoreNavigation.goto with replace", () => {
	beforeEach(() => {
		window.localStorage.clear();
		vi.mocked(storeAnalytics.track).mockClear();
	});

	it("swaps the current history entry without adding one", () => {
		const nav = new StoreNavigation("/main");
		nav.goto("shop");
		const lengthBefore = window.history.length;
		const depthBefore = (window.history.state as DepthState).depth;

		expect(nav.goto("collection", { replace: true })).toBe(true);

		expect(nav.current).toBe("collection");
		expect(window.history.length).toBe(lengthBefore);
		expect(window.history.state).toMatchObject({ screen: "collection", depth: depthBefore });
		expect(window.location.pathname).toBe("/collection");
	});

	it("goes back past the replaced screen to the one before it", async () => {
		const nav = new StoreNavigation("/decks");
		nav.goto("shop");
		nav.goto("collection", { replace: true });

		nav.back();

		await vi.waitFor(() => expect(nav.current).toBe("decks"));
	});

	it("still refuses a screen whose guard fails", () => {
		const nav = new StoreNavigation("/shop");
		const stateBefore = window.history.state;

		expect(nav.goto("lobby", { replace: true })).toBe(false);

		expect(nav.current).toBe("shop");
		expect(window.history.state).toEqual(stateBefore);
	});

	it("still asks the current screen's leave guard", () => {
		const nav = new StoreNavigation("/shop");
		const leaveGuard = vi.fn(() => false);
		nav.setLeaveGuard(leaveGuard);

		expect(nav.goto("collection", { replace: true })).toBe(false);

		expect(leaveGuard).toHaveBeenCalledWith("collection");
		expect(nav.current).toBe("shop");
	});

	it("tracks and persists the screen like a plain goto", () => {
		const nav = new StoreNavigation("/shop");

		nav.goto("main", { replace: true });

		expect(storeAnalytics.track).toHaveBeenCalledWith(
			"screen_view",
			expect.objectContaining({ screen: "main" })
		);
		expect(window.localStorage.getItem("currentScreen")).toBe("main");
	});
});
