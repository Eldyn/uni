import { describe, it, expect, vi } from "vitest";

vi.mock("$lib/stores/ws.svelte", () => ({
	ws: {
		emit: vi.fn(),
		emitAndWait: vi.fn().mockResolvedValue({}),
		on: vi.fn(() => vi.fn()),
		onOpen: vi.fn(() => vi.fn()),
		onClose: vi.fn(() => vi.fn()),
		connect: vi.fn().mockResolvedValue(undefined),
		connectionStatus: { status: "connected", username: "", room: "", lobby_code: "" }
	},
	ClientAction: new Proxy({}, { get: (_t, key) => String(key) }),
	ServerAction: new Proxy({}, { get: (_t, key) => String(key) })
}));

describe("storeLobby.reset", () => {
	it("clears lobby membership, listings and loading flags", async () => {
		const { storeLobby } = await import("$lib/stores/lobby.svelte");

		storeLobby.current = { invite_code: "ABCD" } as never;
		storeLobby.available = [{ id: 1 } as never];
		storeLobby.isLoadingList = true;
		storeLobby.listError = true;

		storeLobby.reset();

		expect(storeLobby.current).toBeNull();
		expect(storeLobby.available).toEqual([]);
		expect(storeLobby.isLoadingList).toBe(false);
		expect(storeLobby.isLoadingJoin).toBe(false);
		expect(storeLobby.isLoadingStart).toBe(false);
		expect(storeLobby.listError).toBe(false);
	});

	it("removes the persisted lobby_code so a reconnect can't rejoin the previous account's lobby", async () => {
		const { storeLobby } = await import("$lib/stores/lobby.svelte");

		localStorage.setItem("lobby_code", "ABCD12");
		storeLobby.reset();

		expect(localStorage.getItem("lobby_code")).toBeNull();
	});
});

describe("shopServer.reset on logout", () => {
	it("clears the account balance and ledger when the session ends", async () => {
		const { shopServer } = await import("$lib/stores/shopServer.svelte");
		const { storeAuth } = await import("$lib/stores/auth.svelte");
		const { installSessionResets } = await import("$lib/stores/session");

		installSessionResets();
		shopServer.balance = 1240;
		shopServer.status = "ready";
		shopServer.ledger = [
			{ amount: 20, source: "match_base", ref: "match-1", created_at: 1_760_000_000 }
		];

		storeAuth.setLoggedOut();

		expect(shopServer.balance).toBe(0);
		expect(shopServer.ledger).toEqual([]);
		expect(shopServer.status).toBe("idle");
	});
});

describe("storeGame.reset", () => {
	it("clears match state and pending prompt/window", async () => {
		const { storeGame } = await import("$lib/stores/game.svelte");

		storeGame.state = { players: [] } as never;
		storeGame.activePrompt = { prompt_id: "choose_color" } as never;
		storeGame.activeWindow = { windowId: "1" } as never;
		storeGame.isActionPending = true;
		storeGame.turnTimeRemaining = 2;

		storeGame.reset();

		expect(storeGame.state).toBeNull();
		expect(storeGame.activePrompt).toBeNull();
		expect(storeGame.activeWindow).toBeNull();
		expect(storeGame.isActionPending).toBe(false);
		expect(storeGame.turnTimeRemaining).toBe(15);
	});
});

describe("storeStats.reset", () => {
	it("clears the previous account's stats and leaderboard", async () => {
		const { storeStats } = await import("$lib/stores/stats.svelte");

		storeStats.myStats = { username: "eldyn" } as never;
		storeStats.leaderboard = [{ username: "eldyn" } as never];
		storeStats.isLoading = true;

		storeStats.reset();

		expect(storeStats.myStats).toBeNull();
		expect(storeStats.leaderboard).toEqual([]);
		expect(storeStats.isLoading).toBe(false);
	});
});

describe("logout from a live session", () => {
	async function signedIn() {
		const { storeAuth } = await import("$lib/stores/auth.svelte");
		storeAuth.username = "eldyn";
		storeAuth.isLoggedIn = true;
		storeAuth.isGuest = false;
		storeAuth.avatar = "";
		return storeAuth;
	}

	it("leaves a running match, lands on Home and opens the login form", async () => {
		const { installSessionResets } = await import("$lib/stores/session");
		const { storeNavigation } = await import("$lib/stores/navigation.svelte");
		const { storeGame } = await import("$lib/stores/game.svelte");
		const { storeLobby } = await import("$lib/stores/lobby.svelte");
		const { ws } = await import("$lib/stores/ws.svelte");
		const storeAuth = await signedIn();
		installSessionResets();

		storeGame.state = { players: [] } as never;
		storeLobby.current = { invite_code: "ABCDEF", members: [], host: "eldyn" } as never;
		storeNavigation.current = "game";
		const guard = vi.fn(() => false);
		storeNavigation.setLeaveGuard(guard);
		vi.stubGlobal(
			"fetch",
			vi.fn().mockResolvedValue(new Response(JSON.stringify({}), { status: 200 }))
		);

		await storeAuth.logout();

		// The leave guard must not veto an explicit logout.
		expect(guard).not.toHaveBeenCalled();
		expect(ws.emit).toHaveBeenCalledWith("LobbyLeave");
		expect(storeGame.state).toBeNull();
		expect(storeLobby.current).toBeNull();
		expect(storeNavigation.current).toBe("main");
		expect(storeNavigation.isAuthModalOpen).toBe(true);
		expect(storeNavigation.authTab).toBe("login");
		// No in-flight/loading state survives the teardown.
		expect(storeGame.turnTimeRemaining).toBe(15);
		expect(storeLobby.isLoadingJoin).toBe(false);
		expect(storeLobby.isLoadingStart).toBe(false);
		expect(storeAuth.isLoading).toBe(false);
	});

	it("leaves a lobby the same way even when no match is running", async () => {
		const { installSessionResets } = await import("$lib/stores/session");
		const { storeNavigation } = await import("$lib/stores/navigation.svelte");
		const { storeGame } = await import("$lib/stores/game.svelte");
		const { storeLobby } = await import("$lib/stores/lobby.svelte");
		const storeAuth = await signedIn();
		installSessionResets();

		storeGame.reset();
		storeLobby.current = { invite_code: "ABCDEF", members: [], host: "eldyn" } as never;
		storeNavigation.current = "lobby";
		const guard = vi.fn(() => false);
		storeNavigation.setLeaveGuard(guard);
		vi.stubGlobal(
			"fetch",
			vi.fn().mockResolvedValue(new Response(JSON.stringify({}), { status: 200 }))
		);

		await storeAuth.logout();

		expect(guard).not.toHaveBeenCalled();
		expect(storeLobby.current).toBeNull();
		expect(storeNavigation.current).toBe("main");
		expect(storeNavigation.isAuthModalOpen).toBe(true);
	});
});

describe("session identity sync", () => {
	const freshLoadout = { shape: "fresh", skin: "fresh", slots: {} };

	function fetchForAccount() {
		const fetchMock = vi.fn(async (input: RequestInfo | URL) => {
			const url = String(input);
			if (url === "/avatar/loadout/me") {
				return new Response(JSON.stringify({ loadout: freshLoadout }), { status: 200 });
			}
			if (url === "/cosmetics/me") {
				return new Response(
					JSON.stringify({ slots: { card_face: "fresh", card_back: null, playmat: null } }),
					{ status: 200 }
				);
			}
			if (url === "/economy/me") {
				return new Response(JSON.stringify({ balance: 321, owned: [], ledger: [] }), {
					status: 200
				});
			}
			return new Response("{}", { status: 404 });
		});
		vi.stubGlobal("fetch", fetchMock);
		return fetchMock;
	}

	it("resets guest leftovers, then hydrates the new account", async () => {
		const { storeAuth } = await import("$lib/stores/auth.svelte");
		const { sessionIdentity, syncSessionStores } = await import("$lib/stores/session");
		const { storeAvatar } = await import("$lib/stores/avatar.svelte");
		const { storeCosmetics } = await import("$lib/stores/cosmetics.svelte");
		const { shopServer } = await import("$lib/stores/shopServer.svelte");
		const { storeCatalog } = await import("$lib/stores/catalog.svelte");

		storeAuth.username = "guest-1";
		storeAuth.isGuest = true;
		storeAuth.isLoggedIn = false;
		const guestKey = sessionIdentity();

		storeAvatar.loadout = { shape: "stale", skin: "stale", slots: {} };
		storeAvatar.status = "ready";
		storeCosmetics.status = "ready";
		shopServer.balance = 999;
		shopServer.status = "ready";
		storeCatalog.rules = [{ id: "stale", label: "stale", description: "stale" }];

		storeAuth.isGuest = false;
		storeAuth.isLoggedIn = true;
		storeAuth.username = "alice";
		const fetchMock = fetchForAccount();

		await syncSessionStores(guestKey);

		expect(fetchMock).toHaveBeenCalledWith("/avatar/loadout/me", expect.anything());
		expect(fetchMock).toHaveBeenCalledWith("/cosmetics/me", expect.anything());
		expect(fetchMock).toHaveBeenCalledWith("/economy/me", expect.anything());
		expect(storeAvatar.loadout).toEqual(freshLoadout);
		expect(storeAvatar.status).toBe("ready");
		expect(storeCosmetics.status).toBe("ready");
		expect(shopServer.balance).toBe(321);
		expect(shopServer.status).toBe("ready");
		expect(storeCatalog.rules).toEqual([]);
	});

	it("resets the account stores when it becomes a guest", async () => {
		const { storeAuth } = await import("$lib/stores/auth.svelte");
		const { sessionIdentity, syncSessionStores } = await import("$lib/stores/session");
		const { storeAvatar } = await import("$lib/stores/avatar.svelte");
		const { storeCosmetics } = await import("$lib/stores/cosmetics.svelte");
		const { shopServer } = await import("$lib/stores/shopServer.svelte");
		const { storeCatalog } = await import("$lib/stores/catalog.svelte");

		storeAuth.username = "alice";
		storeAuth.isLoggedIn = true;
		storeAuth.isGuest = false;
		const accountKey = sessionIdentity();

		storeAvatar.loadout = { shape: "alice", skin: "alice", slots: {} };
		storeAvatar.status = "ready";
		storeCosmetics.slots = {
			card_face: "alice",
			card_back: "alice",
			playmat: "alice",
			background: null
		};
		storeCosmetics.status = "ready";
		shopServer.balance = 42;
		shopServer.status = "ready";
		storeCatalog.rules = [{ id: "alice", label: "alice", description: "alice" }];
		const fetchMock = fetchForAccount();

		storeAuth.isLoggedIn = false;
		storeAuth.isGuest = true;
		storeAuth.username = "guest-2";

		await syncSessionStores(accountKey);

		expect(fetchMock).not.toHaveBeenCalled();
		expect(storeAvatar.loadout).toBeNull();
		expect(storeAvatar.status).toBe("idle");
		expect(storeCosmetics.slots).toEqual({
			card_face: null,
			card_back: null,
			playmat: null,
			background: null
		});
		expect(storeCosmetics.status).toBe("idle");
		expect(shopServer.balance).toBe(0);
		expect(shopServer.status).toBe("idle");
		expect(storeCatalog.rules).toEqual([]);
	});
});
