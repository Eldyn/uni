import { describe, it, expect, vi, beforeEach } from "vitest";

const { beforeLogout, gameMock, lobbyMock } = vi.hoisted(() => ({
	beforeLogout: [] as Array<() => void | Promise<void>>,
	gameMock: {
		state: null as unknown,
		isPreview: false,
		get inMatch() {
			return this.state !== null && !this.isPreview;
		},
		quitMatch: vi.fn(async () => {}),
		reset: vi.fn()
	},
	lobbyMock: { isInLobby: false, leave: vi.fn(async () => {}), reset: vi.fn() }
}));

vi.mock("$stores/auth.svelte", () => ({
	storeAuth: {
		onBeforeLogout(handler: () => void | Promise<void>) {
			beforeLogout.push(handler);
			return () => {};
		},
		onLoggedOut: () => () => {}
	}
}));
vi.mock("$stores/game.svelte", () => ({ storeGame: gameMock }));
vi.mock("$stores/lobby.svelte", () => ({ storeLobby: lobbyMock }));
vi.mock("$stores/navigation.svelte", () => ({ storeNavigation: { setLeaveGuard: vi.fn() } }));
vi.mock("$stores/avatar.svelte", () => ({ storeAvatar: { reset: vi.fn() } }));
vi.mock("$stores/catalog.svelte", () => ({ storeCatalog: { reset: vi.fn() } }));
vi.mock("$stores/chat.svelte", () => ({ chatStore: { reset: vi.fn() } }));
vi.mock("$stores/cosmetics.svelte", () => ({ storeCosmetics: { reset: vi.fn() } }));
vi.mock("$stores/shop.svelte", () => ({ storeShop: { reset: vi.fn() } }));
vi.mock("$stores/stats.svelte", () => ({ storeStats: { reset: vi.fn() } }));

import { installSessionResets } from "$stores/session";

installSessionResets();

async function logout() {
	for (const handler of beforeLogout) await handler();
}

describe("logout with a shop preview", () => {
	beforeEach(() => {
		gameMock.state = null;
		gameMock.isPreview = false;
		lobbyMock.isInLobby = false;
		vi.clearAllMocks();
	});

	it("quits a real match", async () => {
		gameMock.state = {};
		await logout();
		expect(gameMock.quitMatch).toHaveBeenCalledTimes(1);
	});

	it("does not quit when only a preview holds the state", async () => {
		gameMock.state = {};
		gameMock.isPreview = true;
		await logout();
		expect(gameMock.quitMatch).not.toHaveBeenCalled();
	});

	it("leaves the lobby when previewing from a lobby", async () => {
		gameMock.state = {};
		gameMock.isPreview = true;
		lobbyMock.isInLobby = true;
		await logout();
		expect(gameMock.quitMatch).not.toHaveBeenCalled();
		expect(lobbyMock.leave).toHaveBeenCalledTimes(1);
	});
});
