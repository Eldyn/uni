import { describe, it, expect, vi, beforeEach } from "vitest";

const { handlers, emitted } = vi.hoisted(() => ({
	handlers: {} as Record<string, (data: unknown) => void>,
	emitted: [] as string[]
}));

vi.mock("$lib/stores/ws.svelte", () => ({
	ServerAction: {
		Success: "success",
		Error: "error",
		LobbyList: "lobby_list",
		LobbyJoined: "lobby_joined",
		LobbyUpdated: "lobby_updated",
		LobbyLeft: "lobby_left",
		LobbyEvicted: "lobby_evicted",
		LoadoutChanged: "loadout_changed",
		MatchStateUpdated: "match_state_updated",
		MatchEvent: "match_event",
		MatchOver: "match_over"
	},
	ClientAction: {
		MatchPlayCard: "match_play_card",
		MatchDrawCard: "match_draw_card",
		MatchClientReady: "match_client_ready"
	},
	ws: {
		on(action: string, handler: (data: unknown) => void) {
			handlers[action] = handler;
			return () => {};
		},
		onOpen: () => () => {},
		onClose: () => () => {},
		emit(action: string) {
			emitted.push(action);
		},
		emitAndWait: async () => ({ ok: false })
	}
}));

vi.mock("$lib/stores/auth.svelte", () => ({ storeAuth: { username: "alice" } }));

import { storeGame, type GameState } from "$lib/stores/game.svelte";
import { acquirePreview } from "$lib/gamePreview/previewSession";

function previewState(turn = "alice"): GameState {
	return {
		active_type: "red",
		current_turn: turn,
		play_direction: 1,
		players: [
			{ username: "alice", card_count: 5, is_bot: false },
			{ username: "bot_1", card_count: 5, is_bot: true },
			{ username: "bot_2", card_count: 5, is_bot: true }
		],
		pending_draws: 0,
		draw_pile_size: 40
	};
}

function realSnapshot() {
	handlers["match_state_updated"]({
		match_state: {
			current_player: "carol",
			active_type: "blue",
			players: [
				{ username: "alice", card_count: 7, is_bot: false },
				{ username: "carol", card_count: 7, is_bot: false }
			],
			draw_pile: { count: 80 }
		},
		action_required: null
	});
}

function realMatchStart() {
	handlers["match_event"]({
		sequence: 1,
		id: "match_start",
		payload: { defs_digest: "d", mods: [], deck_id: "uni", deck_name: "Classic", settings: {} }
	});
}

describe("previewSession", () => {
	beforeEach(() => {
		storeGame.reset();
		emitted.length = 0;
	});

	it("acquires a preview and seeds the store", () => {
		const handle = acquirePreview(previewState());
		expect(handle).not.toBeNull();
		expect(handle?.active).toBe(true);
		expect(storeGame.isPreview).toBe(true);
		expect(storeGame.inMatch).toBe(false);
	});

	it("returns null while a real match is present", () => {
		realSnapshot();
		expect(acquirePreview(previewState())).toBeNull();
		expect(storeGame.inMatch).toBe(true);
	});

	it("returns null while another preview runs", () => {
		acquirePreview(previewState());
		expect(acquirePreview(previewState())).toBeNull();
	});

	it("setState moves the preview state while active", () => {
		const handle = acquirePreview(previewState())!;
		handle.setState(previewState("bot_1"));
		expect(storeGame.state?.current_turn).toBe("bot_1");
	});

	it("release ends the preview it owns", () => {
		const handle = acquirePreview(previewState())!;
		handle.release();
		expect(handle.active).toBe(false);
		expect(storeGame.isPreview).toBe(false);
		expect(storeGame.state).toBeNull();
	});

	it("release twice is harmless", () => {
		const handle = acquirePreview(previewState())!;
		handle.release();
		handle.release();
		expect(storeGame.state).toBeNull();
	});

	it("a real match_start mid-preview deactivates the handle; release keeps the real match", () => {
		const handle = acquirePreview(previewState())!;
		realMatchStart();
		expect(handle.active).toBe(false);
		realSnapshot();
		const real = storeGame.state;

		handle.setState(previewState("bot_1"));
		handle.release();

		expect(storeGame.state).toBe(real);
		expect(storeGame.state?.current_turn).toBe("carol");
		expect(storeGame.matchIntroPending).toBe(true);
		expect(storeGame.inMatch).toBe(true);
	});

	it("a stale handle cannot end or write a later preview", () => {
		const stale = acquirePreview(previewState())!;
		realMatchStart();
		realSnapshot();
		storeGame.returnToLobby();
		const fresh = acquirePreview(previewState())!;
		expect(fresh).not.toBeNull();

		stale.setState(previewState("bot_2"));
		stale.release();

		expect(stale.active).toBe(false);
		expect(fresh.active).toBe(true);
		expect(storeGame.isPreview).toBe(true);
		expect(storeGame.state?.current_turn).toBe("alice");
	});

	it("a logout reset deactivates the handle", () => {
		const handle = acquirePreview(previewState())!;
		storeGame.reset();
		expect(handle.active).toBe(false);
	});

	it("a preview never sends on the socket", () => {
		const handle = acquirePreview(previewState())!;
		storeGame.playCard(1);
		storeGame.drawCard();
		storeGame.sendClientReady();
		handle.release();
		expect(emitted).toEqual([]);
	});
});
