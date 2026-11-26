import { describe, it, expect, vi, beforeEach } from "vitest";
import { render } from "@testing-library/svelte";
import { storeNavigation } from "$lib/stores/navigation.svelte";
import App from "../../../App.svelte";

class StubResizeObserver {
	observe() {}
	unobserve() {}
	disconnect() {}
}
vi.stubGlobal("ResizeObserver", StubResizeObserver);

vi.mock("$lib/stores/analytics.svelte", () => ({ storeAnalytics: { track: vi.fn() } }));
vi.mock("$lib/stores/audio.svelte", () => ({ storeAudio: { init: vi.fn(), playSfx: vi.fn() } }));
vi.mock("$components/game/GameScreen.svelte", () => ({ default: () => null }));
vi.mock("$components/game/GameLoader.svelte", () => ({ default: () => null }));
vi.mock(import("$lib/stores/ws.svelte"), async (importOriginal) => {
	const actual = await importOriginal();
	return {
		...actual,
		ws: {
			connect: vi.fn().mockResolvedValue(undefined),
			on: vi.fn(() => () => {}),
			onOpen: vi.fn()
		}
	};
});
vi.mock("$lib/stores/game.svelte", () => ({ storeGame: { state: null, inMatch: true } }));
vi.mock("$lib/stores/lobby.svelte", () => ({
	storeLobby: { isInLobby: false, join: vi.fn() }
}));
vi.mock("$stores/session", () => ({
	installSessionResets: vi.fn(),
	sessionIdentity: () => "anonymous",
	syncSessionStores: vi.fn().mockResolvedValue("anonymous")
}));
vi.mock("$lib/stores/auth.svelte", () => ({
	storeAuth: {
		username: "eldyn",
		avatar: "",
		isLoggedIn: true,
		isGuest: false,
		emailVerified: true,
		checkSession: vi.fn().mockResolvedValue(true),
		onLoggedOut: vi.fn()
	}
}));

describe("App backdrop during a match", () => {
	beforeEach(() => {
		storeNavigation.current = "game";
	});

	it("does not mount the lobby backdrop on the game screen", async () => {
		const { container } = render(App);
		await vi.waitFor(() => {});
		expect(container.querySelector(".shop-backdrop")).toBeNull();
	});
});
