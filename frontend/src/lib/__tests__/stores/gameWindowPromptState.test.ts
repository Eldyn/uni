import { describe, it, expect, beforeEach, afterEach, vi } from "vitest";

// Mock ws.svelte with all ServerAction and ClientAction values.
vi.mock("$lib/stores/ws.svelte", () => ({
	ServerAction: {
		Success: "success",
		Error: "error",
		LobbyList: "lobby_list",
		LobbyJoined: "lobby_joined",
		LobbyUpdated: "lobby_updated",
		LobbyLeft: "lobby_left",
		LobbyEvicted: "lobby_evicted",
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
		MatchSubmitInput: "match_submit_input",
		MatchExit: "match_exit",
		LobbyList: "lobby_list",
		LobbyCreate: "lobby_create",
		LobbyJoin: "lobby_join",
		LobbyRejoin: "lobby_rejoin",
		LobbyQuickJoin: "lobby_quick_join",
		LobbyLeave: "lobby_leave",
		LobbyToggleReady: "lobby_toggle_ready",
		LobbyPromote: "lobby_promote",
		LobbyKick: "lobby_kick",
		LobbyUpdateSettings: "lobby_update_settings",
		LobbyStartMatch: "lobby_start_match",
		ChatSend: "chat_send",
		ChatHistoryRequest: "chat_history_request",
		FriendRequest: "friend_request",
		FriendResponse: "friend_response",
		FriendListRequest: "friend_list_request",
		MetadataRequest: "metadata_request"
	},
	ws: {
		on(action: string, handler: any) {
			if (!(globalThis as any).__wsTestHandlers) {
				(globalThis as any).__wsTestHandlers = {};
			}
			(globalThis as any).__wsTestHandlers[action] = handler;
			return () => {};
		},
		onOpen() {
			return () => {};
		},
		onClose(handler: any) {
			if (!(globalThis as any).__wsTestHandlers) {
				(globalThis as any).__wsTestHandlers = {};
			}
			(globalThis as any).__wsTestHandlers.onClose = handler;
			return () => {};
		},
		emit() {},
		emitAndWait: async () => ({ ok: false })
	}
}));

import { storeGame } from "$lib/stores/game.svelte";
import { storeAuth } from "$lib/stores/auth.svelte";
import { promptDrawGate } from "$lib/stores/promptDrawGate.svelte";

function handler(action: string): (payload: any) => void {
	const h = (globalThis as any).__wsTestHandlers?.[action];
	if (!h) throw new Error(`${action} handler was not registered`);
	return h;
}

function frame(seq: number, type: string, payload: unknown = {}) {
	return { action: "match_event", sequence: seq, id: type, payload };
}

function liveState() {
	return {
		current_turn: "alice",
		players: [{ username: "alice", card_count: 3, hand: [], is_bot: false }]
	} as never;
}

function snapshot(matchState: Record<string, unknown> = {}) {
	return {
		match_state: {
			current_player: "alice",
			active_type: "red",
			players: [{ username: "alice", card_count: 5, is_bot: false }],
			draw_pile: { count: 40 },
			...matchState
		},
		action_required: null
	};
}

// INFO: `window_open.deadline_ms` is a REMAINING duration; the snapshot window
// deadline and `turn_advance.deadline_ms` are ABSOLUTE epoch-ms values.
const WINDOW_OPEN = {
	window_id: "42",
	deadline_ms: 5000,
	targets: ["alice", "bob"],
	eligible_filter_digest: "digest-1"
};

const PROMPT_OPEN = {
	prompt_id: "choose_color",
	kind: "choose_color",
	payload: { options: ["red", "blue"] },
	response_schema: { type: "string", enum: ["red", "blue"] },
	duration_ms: 15000,
	deadline_ms: 0
};

describe("storeGame turn/window/prompt state", () => {
	beforeEach(() => {
		vi.useFakeTimers();
		promptDrawGate.releaseAll();
		storeGame.reset();
	});

	afterEach(() => {
		promptDrawGate.releaseAll();
		vi.useRealTimers();
	});

	it("normalizes the absolute turn_advance deadline and ticks it down", () => {
		const now = Date.now();
		handler("match_event")(
			frame(1, "turn_advance", { from: "a", to: "b", direction: 1, deadline_ms: now + 7000 })
		);

		expect(storeGame.turnTimeRemaining).toBe(7);
		vi.advanceTimersByTime(1000);
		expect(storeGame.turnTimeRemaining).toBe(6);
	});

	it("normalizes the remaining window_opened deadline to an absolute deadline and counts down", () => {
		const now = Date.now();
		handler("match_event")(frame(1, "window_opened", WINDOW_OPEN));

		expect(storeGame.activeWindow).toEqual({
			windowId: "42",
			deadlineAt: now + 5000,
			durationMs: 5000,
			holdMs: 0,
			kinds: [],
			responders: ["alice", "bob"],
			eligibleFilterDigest: "digest-1"
		});
		expect(storeGame.activeTimer?.deadlineAt).toBe(now + 5000);
	});

	it("closes the response window on window_closed", () => {
		const onEvent = handler("match_event");
		onEvent(frame(1, "window_opened", WINDOW_OPEN));
		onEvent(frame(2, "window_closed", { window_id: "42", outcome: "default" }));

		expect(storeGame.activeWindow).toBeNull();
	});

	it("sets the active prompt on prompt_open and clears it only on a matching prompt_close", () => {
		const onEvent = handler("match_event");
		onEvent(frame(1, "prompt_opened", PROMPT_OPEN));
		expect(storeGame.activePrompt?.prompt_id).toBe("choose_color");

		onEvent(frame(2, "prompt_answered", { prompt_id: "choose_value", outcome: "answered" }));
		expect(storeGame.activePrompt?.prompt_id).toBe("choose_color");

		onEvent(frame(3, "prompt_answered", { prompt_id: "choose_color", outcome: "answered" }));
		expect(storeGame.activePrompt).toBeNull();
	});

	it("waits for the incoming draw to land before arming the prompt clock", () => {
		const previousUsername = storeAuth.username;
		storeAuth.username = "alice";
		storeGame.state = liveState();
		try {
			const onEvent = handler("match_event");
			const openedAt = Date.now();
			onEvent(
				frame(1, "cards_drawn", {
					target: "alice",
					count: 1,
					hand_size_after: 3,
					from_debt: false,
					source_pile: "draw_pile",
					cards: [7]
				})
			);
			onEvent(frame(2, "prompt_opened", PROMPT_OPEN));

			expect(storeGame.activePrompt).toBeNull();
			expect(storeGame.activeTimer).toBeNull();

			vi.advanceTimersByTime(2000);
			expect(storeGame.activePrompt).toBeNull();
			expect(storeGame.activeTimer).toBeNull();

			promptDrawGate.release(1);
			expect(storeGame.activePrompt?.prompt_id).toBe("choose_color");
			expect(storeGame.activeTimer?.deadlineAt).toBe(Date.now() + PROMPT_OPEN.duration_ms);
			expect(storeGame.activeTimer?.deadlineAt).toBe(openedAt + 2000 + PROMPT_OPEN.duration_ms);
		} finally {
			storeAuth.username = previousUsername;
		}
	});

	it("leaves a prompt with no local draw immediate", () => {
		const now = Date.now();
		handler("match_event")(frame(1, "prompt_opened", PROMPT_OPEN));

		expect(storeGame.activePrompt?.prompt_id).toBe("choose_color");
		expect(storeGame.activeTimer?.deadlineAt).toBe(now + PROMPT_OPEN.duration_ms);
	});

	it("does not gate a prompt whose sequence precedes the draw", () => {
		const previousUsername = storeAuth.username;
		storeAuth.username = "alice";
		storeGame.state = liveState();
		try {
			const onEvent = handler("match_event");
			const now = Date.now();
			onEvent(frame(2, "prompt_opened", PROMPT_OPEN));
			onEvent(
				frame(5, "cards_drawn", {
					target: "alice",
					count: 1,
					hand_size_after: 3,
					from_debt: false,
					source_pile: "draw_pile",
					cards: [7]
				})
			);

			expect(promptDrawGate.hasBefore(2)).toBe(false);
			expect(storeGame.activePrompt?.prompt_id).toBe("choose_color");
			expect(storeGame.activeTimer?.deadlineAt).toBe(now + PROMPT_OPEN.duration_ms);
		} finally {
			storeAuth.username = previousUsername;
		}
	});

	it("does not gate on an opponent draw", () => {
		const now = Date.now();
		const onEvent = handler("match_event");
		onEvent(
			frame(1, "cards_drawn", {
				target: "bob",
				count: 2,
				hand_size_after: 5,
				from_debt: false,
				source_pile: "draw_pile",
				cards: [7, 8]
			})
		);
		onEvent(frame(2, "prompt_opened", PROMPT_OPEN));

		expect(storeGame.activePrompt?.prompt_id).toBe("choose_color");
		expect(storeGame.activeTimer?.deadlineAt).toBe(now + PROMPT_OPEN.duration_ms);
	});

	it("releases a held prompt on a sequence-gap desync", () => {
		const previousUsername = storeAuth.username;
		storeAuth.username = "alice";
		storeGame.state = liveState();
		try {
			const onEvent = handler("match_event");
			onEvent(
				frame(1, "cards_drawn", {
					target: "alice",
					count: 1,
					hand_size_after: 3,
					from_debt: false,
					source_pile: "draw_pile",
					cards: [7]
				})
			);
			onEvent(frame(2, "prompt_opened", PROMPT_OPEN));
			expect(storeGame.activePrompt).toBeNull();

			onEvent(frame(10, "turn_advance", { from: "a", to: "b", direction: 1 }));

			expect(storeGame.desynced).toBe(true);
			expect(storeGame.activePrompt?.prompt_id).toBe("choose_color");
		} finally {
			storeAuth.username = previousUsername;
		}
	});

	it("releases a held prompt when the socket closes", () => {
		const previousUsername = storeAuth.username;
		storeAuth.username = "alice";
		storeGame.state = liveState();
		try {
			const onEvent = handler("match_event");
			onEvent(
				frame(1, "cards_drawn", {
					target: "alice",
					count: 1,
					hand_size_after: 3,
					from_debt: false,
					source_pile: "draw_pile",
					cards: [7]
				})
			);
			onEvent(frame(2, "prompt_opened", PROMPT_OPEN));
			expect(storeGame.activePrompt).toBeNull();

			handler("onClose")();

			expect(promptDrawGate.hasBefore(1)).toBe(false);
			expect(storeGame.activePrompt).toBeNull();
		} finally {
			storeAuth.username = previousUsername;
		}
	});

	it("keeps an in-flight draw hold across a normal snapshot", () => {
		promptDrawGate.hold(6);

		handler("match_state_updated")(snapshot({ prompts: [] }));

		expect(promptDrawGate.hasBefore(6)).toBe(true);
	});

	it("drops stale holds on the first snapshot after a reconnect", () => {
		promptDrawGate.hold(6);
		handler("onClose")();

		handler("match_state_updated")(snapshot({ prompts: [] }));

		expect(promptDrawGate.hasBefore(6)).toBe(false);
	});

	it("hydrates the absolute snapshot window deadline and prompt", () => {
		const now = Date.now();
		handler("match_state_updated")(
			snapshot({
				window: {
					window_id: "9",
					deadline_ms: now + 3000,
					targets: ["alice"],
					eligible_filter_digest: "digest-9",
					responses: []
				},
				prompts: [
					{
						prompt_id: "choose_player",
						kind: "choose_player",
						payload: { candidates: ["bob"] },
						response_schema: { type: "string" },
						deadline_ms: 0
					}
				]
			})
		);

		expect(storeGame.activeWindow).toEqual({
			windowId: "9",
			deadlineAt: now + 3000,
			durationMs: 3000,
			holdMs: 0,
			kinds: [],
			responders: ["alice"],
			eligibleFilterDigest: "digest-9"
		});
		expect(storeGame.activePrompt?.prompt_id).toBe("choose_player");
	});

	it("clears window and prompt when the snapshot reports none", () => {
		const onEvent = handler("match_event");
		onEvent(frame(1, "window_opened", WINDOW_OPEN));
		onEvent(frame(2, "prompt_opened", PROMPT_OPEN));

		handler("match_state_updated")(snapshot({ window: null, prompts: [] }));

		expect(storeGame.activeWindow).toBeNull();
		expect(storeGame.activePrompt).toBeNull();
	});

	it("clears window and prompt on reset", () => {
		const onEvent = handler("match_event");
		onEvent(frame(1, "window_opened", WINDOW_OPEN));
		onEvent(frame(2, "prompt_opened", PROMPT_OPEN));

		storeGame.reset();

		expect(storeGame.activeWindow).toBeNull();
		expect(storeGame.activePrompt).toBeNull();
	});

	it("clears window and prompt on returnToLobby", () => {
		const onEvent = handler("match_event");
		onEvent(frame(1, "window_opened", WINDOW_OPEN));
		onEvent(frame(2, "prompt_opened", PROMPT_OPEN));

		storeGame.returnToLobby();

		expect(storeGame.activeWindow).toBeNull();
		expect(storeGame.activePrompt).toBeNull();
	});
});
