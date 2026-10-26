import { describe, it, expect, beforeEach, afterEach, vi } from "vitest";

vi.mock("$lib/utils/idle", () => ({ whenIdle: () => Promise.resolve() }));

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
		onClose() {
			return () => {};
		},
		emit() {},
		emitAndWait: async () => ({ ok: false })
	}
}));

import { storeGame } from "$lib/stores/game.svelte";
import { storeCardDefs, modCacheKey } from "$lib/stores/cardDefs.svelte";
import { storeModSounds } from "$lib/stores/modSounds.svelte";
import { storeAudio } from "$lib/stores/audio.svelte";
import { bindingRegistry } from "$lib/presentation/eventBindings";

function handler(action: string): (payload: any) => void {
	const h = (globalThis as any).__wsTestHandlers?.[action];
	if (!h) throw new Error(`${action} handler was not registered`);
	return h;
}

function frame(seq: number, type: string, payload: unknown = {}) {
	return { action: "match_event", sequence: seq, id: type, payload };
}

const binding = (id: string, sound: string, event = "card_played") => ({
	id,
	def_hash: "0123456789abcdef",
	"uni:format_version": "1.0.0",
	"uni:binding": {
		"uni:event": event,
		"uni:cases": [{ "uni:present": { "uni:sounds": [{ "uni:sound": sound }] } }]
	}
});

const MODS = [{ id: "test", version: "1.0.0", index: 0 }];

const defs = (presentations: unknown[] = []) => ({
	defs_digest: "d1",
	mods: MODS,
	kinds: [],
	presentations
});

const flush = () => new Promise((resolve) => setTimeout(resolve, 0));

describe("storeGame wires the mod sound registry", () => {
	beforeEach(() => {
		storeGame.reset();
		storeCardDefs.reset();
		bindingRegistry.clear();
		storeAudio.setSfxVolume(0.8);
	});

	afterEach(() => {
		vi.restoreAllMocks();
	});

	it("forwards the active card-defs cache key with the defs payload", () => {
		const ingest = vi.spyOn(storeModSounds, "ingestDefs").mockImplementation(() => {});

		handler("match_event")(frame(1, "defs", defs()));

		expect(storeCardDefs.cacheKey).toBe(modCacheKey(MODS));
		expect(ingest).toHaveBeenCalledWith(expect.anything(), storeCardDefs.cacheKey);
	});

	it("prefetches the qualified cue ids of the bindings once idle", async () => {
		const prefetch = vi.spyOn(storeModSounds, "prefetch").mockImplementation(() => {});
		const play = vi.spyOn(storeAudio, "playSfx").mockImplementation(() => {});

		handler("match_event")(frame(1, "defs", defs([binding("test:play_log", "play")])));
		await flush();

		expect(prefetch).toHaveBeenCalledWith(["test:play"]);
		expect(play).not.toHaveBeenCalled();
	});

	it("prefetches a binding's core cue under its dotted id", async () => {
		const prefetch = vi.spyOn(storeModSounds, "prefetch").mockImplementation(() => {});

		handler("match_event")(frame(1, "defs", defs([binding("test:tick", "sfx.ui.tick")])));
		await flush();

		expect(prefetch).toHaveBeenCalledWith(["sfx.ui.tick"]);
	});

	it("prefetches nothing while the SFX volume is muted", async () => {
		const prefetch = vi.spyOn(storeModSounds, "prefetch").mockImplementation(() => {});
		storeAudio.setSfxVolume(0);

		handler("match_event")(frame(1, "defs", defs([binding("test:play_log", "play")])));
		await flush();

		expect(prefetch).not.toHaveBeenCalled();
	});

	it("never plays a cue it prefetches", async () => {
		const play = vi.spyOn(storeAudio, "playSfx").mockImplementation(() => {});

		handler("match_event")(frame(1, "defs", defs([binding("test:play_log", "play")])));
		await flush();

		expect(play).not.toHaveBeenCalled();
	});

	it("lists every binding case sound once, qualified for its mod", () => {
		bindingRegistry.ingestDefs({
			presentations: [
				binding("test:play_log", "play"),
				binding("test:draw_log", "draw"),
				binding("test:play_again", "play", "auto_played")
			]
		});

		expect(bindingRegistry.soundIds().sort()).toEqual(["test:draw", "test:play"]);
	});
});
