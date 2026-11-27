// The lobby leaves the shader backdrop to the shell. It only owns the
// bg_full.png fallback on its host and the stacking level above the backdrop.

import { describe, expect, it, vi } from "vitest";
import { render } from "@testing-library/svelte";

const { leave } = vi.hoisted(() => ({ leave: vi.fn() }));

vi.mock("$stores/auth.svelte", () => ({ storeAuth: { username: "eldyn" } }));
vi.mock("$stores/chat.svelte", () => ({
	chatStore: { friends: [], selectChannel: vi.fn(), open: vi.fn() }
}));
vi.mock("$stores/lobby.svelte", () => ({
	storeLobby: {
		current: {
			invite_code: "ABCD",
			host: "eldyn",
			name: "eldyn's game",
			members: [
				{ username: "eldyn", is_connected: true, is_host: true, is_bot: false, is_ready: false }
			],
			settings: { max_players: 4, bot_count: 0 }
		},
		startEligibility: { canStart: false, reason: "Waiting on players" },
		toggleReady: vi.fn(),
		updateSettings: vi.fn(),
		startMatch: vi.fn(),
		leave,
		isLoadingStart: false
	}
}));
vi.mock("$stores/game.svelte", () => ({ storeGame: { state: null, inMatch: false } }));

import LobbyScreen from "$components/lobby/LobbyScreen.svelte";

describe("LobbyScreen over the shared backdrop", () => {
	it("leaves the backdrop to the shell and keeps the image fallback", () => {
		const { container } = render(LobbyScreen);

		expect(container.querySelector(".shop-backdrop")).toBeNull();

		const host = container.firstElementChild as HTMLElement;
		expect(host.getAttribute("style")).toContain("/assets/bg_full.png");

		const content = container.querySelector<HTMLElement>('[data-testid="lobby-content"]');
		expect(content).toBeInTheDocument();
		expect(content?.classList.contains("relative")).toBe(true);
		expect(content?.classList.contains("z-1")).toBe(true);
	});
});
