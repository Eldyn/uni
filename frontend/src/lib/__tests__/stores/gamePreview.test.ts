import { describe, it, expect, vi, beforeEach } from "vitest";

const { handlers, emitted, auth } = vi.hoisted(() => ({
	handlers: {} as Record<string, (data: unknown) => void>,
	emitted: [] as Array<{ action: string; payload: unknown }>,
	auth: { username: "alice" }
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
		MatchOver: "match_over",
		ChatMessage: "chat_message",
		ChatHistory: "chat_history",
		FriendList: "friend_list",
		Metadata: "metadata"
	},
	ClientAction: {
		MatchPlayCard: "match_play_card",
		MatchDrawCard: "match_draw_card",
		MatchKeepDrawn: "match_keep_drawn",
		MatchClientReady: "match_client_ready",
		MatchPromptResponse: "match_prompt_response",
		MatchWindowResponse: "match_window_response",
		MatchSnapshotRequest: "match_snapshot_request",
		SpectatorView: "spectator_view"
	},
	ws: {
		on(action: string, handler: (data: unknown) => void) {
			handlers[action] = handler;
			return () => {};
		},
		onOpen: () => () => {},
		onClose: () => () => {},
		emit(action: string, payload: unknown) {
			emitted.push({ action, payload });
		},
		emitAndWait: async () => ({ ok: false })
	}
}));

vi.mock("$lib/stores/auth.svelte", () => ({ storeAuth: auth }));

import { storeGame, type GameState } from "$lib/stores/game.svelte";
import { storeCardDefs } from "$lib/stores/cardDefs.svelte";
import { storeModTexts } from "$lib/stores/modTexts.svelte";
import { storeSpectator } from "$lib/stores/spectator.svelte";
import type { MatchEventBeat } from "$lib/stores/matchEventMap";

const MATCH_START_PAYLOAD = {
	defs_digest: "digest-1",
	mods: [],
	deck_id: "uni",
	deck_name: "Classic",
	settings: {}
};

function previewState(): GameState {
	return {
		active_type: "red",
		current_turn: "alice",
		play_direction: 1,
		players: [
			{
				username: "alice",
				card_count: 2,
				is_bot: false,
				hand: [
					{ id: 1, type: "red", value: "five" },
					{ id: 2, type: "red", value: "six" }
				]
			},
			{ username: "bot_1", card_count: 5, is_bot: true },
			{ username: "bot_2", card_count: 5, is_bot: true }
		],
		pending_draws: 0,
		draw_pile_size: 40,
		pendingPlayDrawn: { player: "alice", card: 1 }
	} as unknown as GameState;
}

function realSnapshot(currentPlayer = "carol") {
	return {
		match_state: {
			current_player: currentPlayer,
			active_type: "blue",
			players: [
				{ username: "alice", card_count: 7, is_bot: false },
				{ username: "carol", card_count: 7, is_bot: false }
			],
			draw_pile: { count: 80 }
		},
		action_required: null
	};
}

let sequence = 0;

function matchEvent(id: string, payload: unknown = {}) {
	handlers["match_event"]({ sequence: ++sequence, id, payload });
}

function snapshot(currentPlayer?: string) {
	handlers["match_state_updated"](realSnapshot(currentPlayer));
}

const WINDOW = {
	windowId: "42",
	deadlineAt: Date.now() + 60_000,
	durationMs: 60_000,
	holdMs: 0,
	responders: ["alice"],
	eligibleFilterDigest: "digest-1"
};

function tryEverySend() {
	storeGame.activeWindow = WINDOW as never;
	storeGame.playCard(1);
	storeGame.isActionPending = false;
	storeGame.drawCard();
	storeGame.isActionPending = false;
	storeGame.keepDrawn();
	storeGame.isActionPending = false;
	storeGame.passWindow();
	storeGame.respondToPrompt("p1", "red");
	storeGame.clientReadySent = false;
	storeGame.sendClientReady();
}

describe("storeGame preview guard", () => {
	beforeEach(() => {
		sequence = 0;
		auth.username = "alice";
		storeGame.reset();
		emitted.length = 0;
	});

	it("starts with no preview and inMatch false", () => {
		expect(storeGame.isPreview).toBe(false);
		expect(storeGame.inMatch).toBe(false);
	});

	it("beginPreview seeds the state but inMatch stays false", () => {
		expect(storeGame.beginPreview(previewState())).toBe(true);
		expect(storeGame.isPreview).toBe(true);
		expect(storeGame.state?.players).toHaveLength(3);
		expect(storeGame.matchBegun).toBe(true);
		expect(storeGame.clientReadySent).toBe(true);
		expect(storeGame.inMatch).toBe(false);
	});

	it("inMatch is true for a real match", () => {
		snapshot();
		expect(storeGame.isPreview).toBe(false);
		expect(storeGame.inMatch).toBe(true);
	});

	it("refuses to begin over a real match state", () => {
		snapshot();
		const real = storeGame.state;
		expect(storeGame.beginPreview(previewState())).toBe(false);
		expect(storeGame.isPreview).toBe(false);
		expect(storeGame.state).toBe(real);
	});

	it("refuses to begin once real match frames arrived before the snapshot", () => {
		matchEvent("match_start", MATCH_START_PAYLOAD);
		expect(storeGame.state).toBeNull();
		expect(storeGame.beginPreview(previewState())).toBe(false);
		expect(storeGame.isPreview).toBe(false);
		expect(storeGame.state).toBeNull();
	});

	it("refuses a second preview while one runs", () => {
		storeGame.beginPreview(previewState());
		expect(storeGame.beginPreview(previewState())).toBe(false);
	});

	it("sends nothing on the socket while previewing", () => {
		storeGame.beginPreview(previewState());
		tryEverySend();
		expect(emitted).toEqual([]);
		expect(storeGame.isActionPending).toBe(false);
	});

	it("the same calls do send outside a preview (control)", () => {
		storeGame.state = previewState();
		tryEverySend();
		expect(emitted.map((frame) => frame.action)).toEqual([
			"match_play_card",
			"match_draw_card",
			"match_keep_drawn",
			"match_window_response",
			"match_prompt_response",
			"match_client_ready"
		]);
	});

	it("setPreviewState writes only while previewing", () => {
		const next = { ...previewState(), current_turn: "bot_1" };
		expect(storeGame.setPreviewState(next)).toBe(false);
		expect(storeGame.state).toBeNull();
		storeGame.beginPreview(previewState());
		expect(storeGame.setPreviewState(next)).toBe(true);
		expect(storeGame.state?.current_turn).toBe("bot_1");
	});

	it("endPreview clears a preview", () => {
		storeGame.beginPreview(previewState());
		storeGame.endPreview();
		expect(storeGame.isPreview).toBe(false);
		expect(storeGame.state).toBeNull();
		expect(storeGame.matchBegun).toBe(false);
		expect(storeGame.clientReadySent).toBe(false);
	});

	it("endPreview never touches a real match", () => {
		snapshot();
		storeGame.matchBegun = true;
		const real = storeGame.state;
		storeGame.endPreview();
		expect(storeGame.state).toBe(real);
		expect(storeGame.matchBegun).toBe(true);
		expect(storeGame.inMatch).toBe(true);
	});

	it("endPreview keeps app-level catalogue data (no full reset)", () => {
		const defsReset = vi.spyOn(storeCardDefs, "reset");
		const textsClear = vi.spyOn(storeModTexts, "clear");
		storeGame.beginPreview(previewState());
		storeGame.endPreview();
		expect(defsReset).not.toHaveBeenCalled();
		expect(textsClear).not.toHaveBeenCalled();
		defsReset.mockRestore();
		textsClear.mockRestore();
	});

	it("reset clears the preview flag", () => {
		storeGame.beginPreview(previewState());
		storeGame.reset();
		expect(storeGame.isPreview).toBe(false);
	});
});

describe("storeGame preview: real match data wins", () => {
	beforeEach(() => {
		sequence = 0;
		auth.username = "alice";
		storeGame.reset();
		emitted.length = 0;
	});

	it("a real match_start mid-preview ends the preview, then the snapshot applies", () => {
		storeGame.beginPreview(previewState());

		matchEvent("match_start", MATCH_START_PAYLOAD);
		expect(storeGame.isPreview).toBe(false);
		expect(storeGame.state).toBeNull();
		expect(storeGame.matchIntroPending).toBe(true);
		expect(storeGame.matchBegun).toBe(false);
		expect(storeGame.clientReadySent).toBe(false);

		snapshot();
		expect(storeGame.state?.current_turn).toBe("carol");
		expect(storeGame.state?.players.map((p) => p.username)).toEqual(["alice", "carol"]);
		expect(storeGame.inMatch).toBe(true);
	});

	it("the real match can send its ready frame after the preview ended", () => {
		storeGame.beginPreview(previewState());
		matchEvent("match_start", MATCH_START_PAYLOAD);
		snapshot();
		storeGame.sendClientReady();
		expect(emitted.map((frame) => frame.action)).toEqual(["match_client_ready"]);
	});

	it("a real snapshot mid-preview (rejoin, spectate) replaces the preview state", () => {
		storeGame.beginPreview(previewState());
		snapshot();
		expect(storeGame.isPreview).toBe(false);
		expect(storeGame.state?.current_turn).toBe("carol");
		expect(storeGame.state?.pendingPlayDrawn).toBeNull();
		expect(storeGame.inMatch).toBe(true);
	});

	it("real beats that arrive mid-preview still reach the board after the snapshot", () => {
		const beats: MatchEventBeat[] = [];
		storeGame.onMatchEventBeat((beat) => beats.push(beat));
		storeGame.beginPreview(previewState());

		matchEvent("turn_advance", { from: "alice", to: "carol", direction: 1, deadline_ms: 0 });
		expect(storeGame.isPreview).toBe(false);
		expect(beats).toEqual([]);
		snapshot();
		expect(beats.map((beat) => beat.kind)).toEqual(["turn"]);
	});

	it("a replayed real frame mid-preview still ends the preview", () => {
		storeGame.beginPreview(previewState());
		handlers["match_event"]({ sequence: 1, id: "match_begin", payload: {}, replayed: true });
		expect(storeGame.isPreview).toBe(false);
		expect(storeGame.state).toBeNull();
	});

	it("a real match_over mid-preview ends the preview and never marks it over", () => {
		const preview = previewState();
		storeGame.beginPreview(preview);
		handlers["match_over"]({ winner: "carol" });
		expect(storeGame.isPreview).toBe(false);
		expect(storeGame.state).toBeNull();
		expect(preview.is_over).toBeUndefined();
	});

	it("a match aborted before its snapshot does not block a later preview", () => {
		matchEvent("match_start", MATCH_START_PAYLOAD);
		matchEvent("players_ready", { ready: 1, total: 2 });
		handlers["match_over"]({ winner: "", reason: "aborted" });

		expect(storeGame.lastSeq).toBeNull();
		expect(storeGame.matchIntroPending).toBe(false);
		expect(storeGame.readyProgress).toBeNull();
		expect(storeGame.beginPreview(previewState())).toBe(true);
	});

	it("a lobby loadout_changed frame never writes into the preview state", () => {
		const preview = previewState();
		storeGame.beginPreview(preview);
		handlers["loadout_changed"]({ username: "alice", loadout: { slots: {} } });
		expect(preview.players[0].loadout).toBeUndefined();
	});

	it("leaving a preview while a real match is live keeps the real match", () => {
		storeGame.beginPreview(previewState());
		matchEvent("match_start", MATCH_START_PAYLOAD);
		snapshot();
		matchEvent("match_begin");
		storeSpectator.viewedUsername = "carol";
		const real = storeGame.state;

		storeGame.endPreview();
		expect(storeGame.setPreviewState(previewState())).toBe(false);

		expect(storeGame.state).toBe(real);
		expect(storeGame.matchBegun).toBe(true);
		expect(storeGame.matchIntroPending).toBe(true);
		expect(storeGame.lastSeq).not.toBeNull();
		expect(storeSpectator.viewedUsername).toBe("carol");
		expect(storeGame.inMatch).toBe(true);
	});
});
