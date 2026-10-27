import { describe, it, expect, beforeEach, vi } from "vitest";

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
		MatchSnapshotRequest: "match_snapshot_request",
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
		onClose() {
			return () => {};
		},
		emit() {},
		emitAndWait: async () => ({ ok: false })
	}
}));

import { storeGame, type Card } from "$lib/stores/game.svelte";

function handler(action: string): (payload: any) => void {
	const h = (globalThis as any).__wsTestHandlers?.[action];
	if (!h) throw new Error(`${action} handler was not registered`);
	return h;
}

function liveFrame(sequence: number, id: string, payload: object) {
	return { action: "match_event", sequence, id, payload };
}

function replayedFrame(sequence: number, id: string, payload: object) {
	return { action: "match_event", sequence, id, replayed: true, payload };
}

const HAND = [
	{ slot: 0, card: 101, kind: "uni:red_5", color: "red", value: "5" },
	{ slot: 1, card: 102, kind: "uni:blue_7", color: "blue", value: "7" }
];

function snapshot(cardState: unknown[] | undefined) {
	return {
		match_state: {
			current_player: "alice",
			players: [
				{
					username: "alice",
					card_count: HAND.length,
					is_bot: false,
					hand: HAND
				},
				{ username: "bob", card_count: 4, is_bot: true }
			],
			draw_pile: { count: 40 },
			seq_watermark: 3,
			...(cardState === undefined ? {} : { card_state: cardState })
		},
		action_required: null
	};
}

function cardById(id: number) {
	const hand = storeGame.state?.players.find((p) => p.username === "alice")?.hand ?? [];
	return hand.find((card) => card.id === id);
}

describe("storeGame ingests card state", () => {
	beforeEach(() => {
		storeGame.reset();
	});

	it("parses snapshot card_state and attaches it to the matching card", () => {
		handler("match_state_updated")(
			snapshot([
				{
					card: 101,
					members: { color: "uni:blue" },
					properties: { "uni:revealed": true }
				}
			])
		);

		expect(cardById(101)?.members).toEqual({ color: "uni:blue" });
		expect(cardById(101)?.properties).toEqual({ "uni:revealed": true });
		expect(cardById(102)?.members).toEqual({});
		expect(cardById(102)?.properties).toEqual({});
	});

	it("applies a live card_changed to exactly one card", () => {
		handler("match_state_updated")(snapshot([]));

		handler("match_event")(
			liveFrame(3, "card_changed", { card: 101, slot: "color", member: "uni:blue" })
		);
		handler("match_event")(
			liveFrame(4, "card_changed", {
				card: 101,
				property: "uni:revealed",
				value: true
			})
		);

		expect(cardById(101)?.members).toEqual({ color: "uni:blue" });
		expect(cardById(101)?.properties).toEqual({ "uni:revealed": true });
		expect(cardById(102)?.members).toEqual({});
		expect(cardById(102)?.properties).toEqual({});
	});

	it("redraws exactly the card a rule set writes, once per property", () => {
		handler("match_state_updated")(snapshot([]));
		const seen: number[] = [];
		const off = storeGame.onCardState((card) => seen.push(card.id));

		handler("match_event")(
			liveFrame(3, "card_changed", { card: 101, property: "uni:power", value: 2 })
		);
		handler("match_event")(
			liveFrame(4, "card_changed", { card: 101, property: "uni:revealed", value: true })
		);
		off();

		// INFO: one packet per PropertyChange: two writes on one card notify
		//       twice, and no other card is redrawn.
		expect(seen).toEqual([101, 101]);
		expect(cardById(101)?.properties).toEqual({ "uni:power": 2, "uni:revealed": true });
		expect(cardById(102)?.properties).toEqual({});
		expect(cardById(102)?.members).toEqual({});
	});

	it("mutates nothing when the event carries no card or no visible value", () => {
		handler("match_state_updated")(snapshot([]));

		handler("match_event")(liveFrame(3, "card_changed", { property: "uni:revealed", value: true }));
		handler("match_event")(liveFrame(4, "card_changed", { card: 101, property: "uni:revealed" }));
		handler("match_event")(liveFrame(5, "card_changed", { card: 101, slot: "color" }));

		expect(cardById(101)?.members).toEqual({});
		expect(cardById(101)?.properties).toEqual({});
	});

	it("does not mutate from a tail replay", () => {
		handler("match_state_updated")(snapshot([]));

		handler("match_event")(
			replayedFrame(3, "card_changed", { card: 101, slot: "color", member: "uni:blue" })
		);

		expect(cardById(101)?.members).toEqual({});
	});

	it("ignores an event for an unknown card", () => {
		handler("match_state_updated")(snapshot([]));

		handler("match_event")(
			liveFrame(3, "card_changed", { card: 999, slot: "color", member: "uni:blue" })
		);

		expect(cardById(101)?.members).toEqual({});
		expect(cardById(102)?.members).toEqual({});
		expect(storeGame.state?.players.find((p) => p.username === "bob")?.hand).toBeUndefined();
	});

	it("notifies subscribers with the changed card for the render layer", () => {
		handler("match_state_updated")(snapshot([]));
		const seen: number[] = [];
		const off = storeGame.onCardState((card) => seen.push(card.id));

		handler("match_event")(
			liveFrame(3, "card_changed", { card: 101, slot: "color", member: "uni:blue" })
		);
		off();

		expect(seen).toEqual([101]);
	});
});

describe("storeGame card state map", () => {
	beforeEach(() => {
		storeGame.reset();
	});

	it("keeps snapshot state for a pile card that is not in the visible state", () => {
		handler("match_state_updated")(
			snapshot([
				{
					card: 303,
					members: { color: "uni:green" },
					properties: { "uni:points": 4 }
				}
			])
		);

		expect(storeGame.getCardState(303)).toEqual({
			members: { color: "uni:green" },
			properties: { "uni:points": 4 }
		});

		const historyCard = { id: 303, type: "green", value: "4" } as Card;
		expect(storeGame.withCardState(historyCard)).toMatchObject({
			id: 303,
			members: { color: "uni:green" },
			properties: { "uni:points": 4 }
		});
	});

	it("replaces the map from snapshot truth instead of merging stale entries", () => {
		handler("match_state_updated")(
			snapshot([{ card: 303, members: { color: "uni:green" }, properties: {} }])
		);
		handler("match_state_updated")(
			snapshot([{ card: 101, members: { color: "uni:blue" }, properties: {} }])
		);

		expect(storeGame.getCardState(303)).toBeUndefined();
		expect(storeGame.getCardState(101)).toEqual({
			members: { color: "uni:blue" },
			properties: {}
		});
	});

	it("updates exactly the changed pile card in the map", () => {
		handler("match_state_updated")(
			snapshot([
				{ card: 303, members: { color: "uni:green" }, properties: {} },
				{ card: 304, members: { color: "uni:yellow" }, properties: {} }
			])
		);

		handler("match_event")(
			liveFrame(3, "card_changed", { card: 303, slot: "color", member: "uni:red" })
		);
		handler("match_event")(
			liveFrame(4, "card_changed", { card: 303, property: "uni:points", value: 2 })
		);

		expect(storeGame.getCardState(303)).toEqual({
			members: { color: "uni:red" },
			properties: { "uni:points": 2 }
		});
		expect(storeGame.getCardState(304)).toEqual({
			members: { color: "uni:yellow" },
			properties: {}
		});
	});

	it("clears the map on reset", () => {
		handler("match_state_updated")(
			snapshot([{ card: 303, members: { color: "uni:green" }, properties: {} }])
		);

		storeGame.reset();

		expect(storeGame.getCardState(303)).toBeUndefined();
	});
});
