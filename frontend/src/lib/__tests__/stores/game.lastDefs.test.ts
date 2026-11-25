import { describe, it, expect, beforeEach, vi } from "vitest";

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
		LobbyJoin: "lobby_join",
		LobbyRejoin: "lobby_rejoin",
		LobbyLeave: "lobby_leave",
		MatchSnapshotRequest: "match_snapshot_request"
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

import { storeGame } from "$lib/stores/game.svelte";

function handler(action: string): (payload: any) => void {
	const h = (globalThis as any).__wsTestHandlers?.[action];
	if (!h) throw new Error(`${action} handler was not registered`);
	return h;
}

function frame(seq: number, type: string, payload: unknown = {}) {
	return { action: "match_event", sequence: seq, id: type, payload };
}

describe("storeGame keeps the defs frame for a board that mounts later", () => {
	beforeEach(() => {
		storeGame.reset();
	});

	it("retains the payload of the defs frame it handled", () => {
		const defs = {
			defs_digest: "d1",
			entities: [{ id: "test:bomb_visual", def_hash: "abc", components: {} }]
		};
		handler("match_event")(frame(1, "defs", defs));

		expect(storeGame.lastDefs).toEqual(defs);
	});

	it("drops the retained frame on match teardown", () => {
		handler("match_event")(frame(1, "defs", { defs_digest: "d1", entities: [] }));
		expect(storeGame.lastDefs).not.toBeNull();

		storeGame.returnToLobby();
		expect(storeGame.lastDefs).toBeNull();
	});
});
