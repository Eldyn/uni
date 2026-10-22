import { describe, it, expect, vi, beforeEach } from "vitest";

const {
	chatReset,
	lobbyReset,
	gameReset,
	statsReset,
	avatarReset,
	cosmeticsReset,
	shopReset,
	catalogReset,
	avatarFetchMine,
	cosmeticsFetch,
	shopFetchMine
} = vi.hoisted(() => ({
	chatReset: vi.fn(),
	lobbyReset: vi.fn(),
	gameReset: vi.fn(),
	statsReset: vi.fn(),
	avatarReset: vi.fn(),
	cosmeticsReset: vi.fn(),
	shopReset: vi.fn(),
	catalogReset: vi.fn(),
	avatarFetchMine: vi.fn(),
	cosmeticsFetch: vi.fn(),
	shopFetchMine: vi.fn()
}));

const mockState = vi.hoisted(() => ({
	avatar: { loadout: null as unknown, status: "idle" },
	cosmetics: { status: "idle" },
	shop: { status: "idle" }
}));

vi.mock("$lib/stores/chat.svelte", () => ({ chatStore: { reset: chatReset } }));
vi.mock("$lib/stores/lobby.svelte", () => ({ storeLobby: { reset: lobbyReset } }));
vi.mock("$lib/stores/game.svelte", () => ({ storeGame: { reset: gameReset } }));
vi.mock("$lib/stores/stats.svelte", () => ({ storeStats: { reset: statsReset } }));
vi.mock("$lib/stores/avatar.svelte", () => ({
	storeAvatar: {
		get loadout() {
			return mockState.avatar.loadout;
		},
		set loadout(value) {
			mockState.avatar.loadout = value;
		},
		get status() {
			return mockState.avatar.status;
		},
		set status(value) {
			mockState.avatar.status = value;
		},
		reset: avatarReset,
		fetchMine: avatarFetchMine
	}
}));
vi.mock("$lib/stores/cosmetics.svelte", () => ({
	storeCosmetics: {
		get status() {
			return mockState.cosmetics.status;
		},
		set status(value) {
			mockState.cosmetics.status = value;
		},
		reset: cosmeticsReset,
		fetch: cosmeticsFetch
	}
}));
vi.mock("$lib/stores/shop.svelte", () => ({
	storeShop: {
		get status() {
			return mockState.shop.status;
		},
		set status(value) {
			mockState.shop.status = value;
		},
		reset: shopReset,
		fetchMine: shopFetchMine
	}
}));
vi.mock("$lib/stores/catalog.svelte", () => ({ storeCatalog: { reset: catalogReset } }));

beforeEach(() => {
	vi.resetAllMocks();
	vi.resetModules();
	mockState.avatar.loadout = null;
	mockState.avatar.status = "idle";
	mockState.cosmetics.status = "idle";
	mockState.shop.status = "idle";
});

describe("session resets", () => {
	it("resets every session store when auth reports a logout", async () => {
		const { storeAuth } = await import("$lib/stores/auth.svelte");
		const { installSessionResets } = await import("$lib/stores/session");

		installSessionResets();
		(storeAuth as unknown as { setLoggedOut: () => void }).setLoggedOut();

		expect(chatReset).toHaveBeenCalledTimes(1);
		expect(lobbyReset).toHaveBeenCalledTimes(1);
		expect(gameReset).toHaveBeenCalledTimes(1);
		expect(statsReset).toHaveBeenCalledTimes(1);
		expect(avatarReset).toHaveBeenCalledTimes(1);
		expect(cosmeticsReset).toHaveBeenCalledTimes(1);
		expect(shopReset).toHaveBeenCalledTimes(1);
		expect(catalogReset).toHaveBeenCalledTimes(1);
	});

	it("installs its subscription only once", async () => {
		const { storeAuth } = await import("$lib/stores/auth.svelte");
		const { installSessionResets } = await import("$lib/stores/session");

		installSessionResets();
		installSessionResets();
		(storeAuth as unknown as { setLoggedOut: () => void }).setLoggedOut();

		expect(chatReset).toHaveBeenCalledTimes(1);
	});

	it("isolates each store's reset: one throwing must not skip the others", async () => {
		chatReset.mockImplementation(() => {
			throw new Error("boom");
		});
		const errorSpy = vi.spyOn(console, "error").mockImplementation(() => {});

		const { storeAuth } = await import("$lib/stores/auth.svelte");
		const { installSessionResets } = await import("$lib/stores/session");

		installSessionResets();
		(storeAuth as unknown as { setLoggedOut: () => void }).setLoggedOut();

		expect(chatReset).toHaveBeenCalledTimes(1);
		expect(lobbyReset).toHaveBeenCalledTimes(1);
		expect(gameReset).toHaveBeenCalledTimes(1);
		expect(statsReset).toHaveBeenCalledTimes(1);
		expect(avatarReset).toHaveBeenCalledTimes(1);
		expect(cosmeticsReset).toHaveBeenCalledTimes(1);
		expect(shopReset).toHaveBeenCalledTimes(1);
		expect(catalogReset).toHaveBeenCalledTimes(1);
		expect(errorSpy).toHaveBeenCalledTimes(1);

		errorSpy.mockRestore();
	});
});

describe("session identity sync", () => {
	it("resets and hydrates on a guest-to-account change", async () => {
		const { storeAuth } = await import("$lib/stores/auth.svelte");
		const { sessionIdentity, syncSessionStores } = await import("$lib/stores/session");

		avatarReset.mockImplementation(() => {
			mockState.avatar.loadout = null;
			mockState.avatar.status = "idle";
		});
		cosmeticsReset.mockImplementation(() => {
			mockState.cosmetics.status = "idle";
		});
		shopReset.mockImplementation(() => {
			mockState.shop.status = "idle";
		});

		storeAuth.username = "guest-1";
		storeAuth.isGuest = true;
		storeAuth.isLoggedIn = false;
		const guestKey = sessionIdentity();

		mockState.avatar.loadout = { shape: "guest" };
		mockState.avatar.status = "ready";
		mockState.cosmetics.status = "ready";
		mockState.shop.status = "ready";

		storeAuth.isGuest = false;
		storeAuth.isLoggedIn = true;
		storeAuth.username = "alice";

		const key = await syncSessionStores(guestKey);

		expect(key).toBe("account:alice");
		expect(avatarReset).toHaveBeenCalledTimes(1);
		expect(cosmeticsReset).toHaveBeenCalledTimes(1);
		expect(shopReset).toHaveBeenCalledTimes(1);
		expect(catalogReset).toHaveBeenCalledTimes(1);
		expect(avatarFetchMine).toHaveBeenCalledTimes(1);
		expect(cosmeticsFetch).toHaveBeenCalledTimes(1);
		expect(shopFetchMine).toHaveBeenCalledTimes(1);
	});

	it("resets an account's stores without fetching when it becomes a guest", async () => {
		const { storeAuth } = await import("$lib/stores/auth.svelte");
		const { sessionIdentity, syncSessionStores } = await import("$lib/stores/session");

		storeAuth.username = "alice";
		storeAuth.isLoggedIn = true;
		storeAuth.isGuest = false;
		const accountKey = sessionIdentity();

		storeAuth.isLoggedIn = false;
		storeAuth.isGuest = true;
		storeAuth.username = "guest-2";

		await syncSessionStores(accountKey);

		expect(avatarReset).toHaveBeenCalledTimes(1);
		expect(cosmeticsReset).toHaveBeenCalledTimes(1);
		expect(shopReset).toHaveBeenCalledTimes(1);
		expect(catalogReset).toHaveBeenCalledTimes(1);
		expect(avatarFetchMine).not.toHaveBeenCalled();
		expect(cosmeticsFetch).not.toHaveBeenCalled();
		expect(shopFetchMine).not.toHaveBeenCalled();
	});

	it("resets and refetches when account A becomes account B", async () => {
		const { storeAuth } = await import("$lib/stores/auth.svelte");
		const { sessionIdentity, syncSessionStores } = await import("$lib/stores/session");

		storeAuth.username = "alice";
		storeAuth.isLoggedIn = true;
		storeAuth.isGuest = false;
		const aliceKey = sessionIdentity();

		storeAuth.username = "bob";

		expect(await syncSessionStores(aliceKey)).toBe("account:bob");
		expect(avatarReset).toHaveBeenCalledTimes(1);
		expect(avatarFetchMine).toHaveBeenCalledTimes(1);
	});

	it("does not refetch while the identity is unchanged", async () => {
		const { storeAuth } = await import("$lib/stores/auth.svelte");
		const { sessionIdentity, syncSessionStores } = await import("$lib/stores/session");

		storeAuth.username = "alice";
		storeAuth.isLoggedIn = true;
		storeAuth.isGuest = false;

		await syncSessionStores(null);
		expect(avatarFetchMine).toHaveBeenCalledTimes(1);

		await syncSessionStores(sessionIdentity());
		expect(avatarFetchMine).toHaveBeenCalledTimes(1);
		expect(avatarReset).not.toHaveBeenCalled();
	});
});
