// The lobby's deck actions: the exact literal action names and payloads, the
// error codes the panel renders, and the absence of any local settings write.

import { beforeEach, describe, expect, it, vi } from "vitest";

const { emitAndWait } = vi.hoisted(() => ({ emitAndWait: vi.fn() }));

vi.mock("$lib/stores/ws.svelte", () => ({
	ws: {
		emitAndWait,
		emit: vi.fn(),
		on: vi.fn(() => vi.fn()),
		onOpen: vi.fn(() => vi.fn()),
		connect: vi.fn()
	},
	ServerAction: {
		LobbyJoined: "lobby_joined",
		LobbyUpdated: "lobby_updated",
		LobbyLeft: "lobby_left",
		LobbyEvicted: "lobby_evicted",
		MatchStateUpdated: "match_state_updated"
	},
	ClientAction: {}
}));

import { storeLobby } from "$lib/stores/lobby.svelte";

function okResponse() {
	return {
		ok: true,
		action: "success",
		message: "",
		get: () => null
	};
}

function errorResponse(code: string, detail = "") {
	return {
		ok: false,
		action: "error",
		message: "",
		code,
		get: (key: string) => (key === "detail" ? detail : null)
	};
}

function lastCall(): [string, Record<string, unknown>] {
	const call = emitAndWait.mock.calls.at(-1);
	if (!call) throw new Error("emitAndWait was not called");
	return [String(call[0]), call[1] as Record<string, unknown>];
}

describe("lobby store deck actions", () => {
	beforeEach(() => {
		vi.clearAllMocks();
		emitAndWait.mockResolvedValue(okResponse());
	});

	it("selects a saved deck with deck_id", async () => {
		const result = await storeLobby.selectDeck(7);

		expect(result).toEqual({ ok: true });
		const [action, payload] = lastCall();
		expect(action).toBe("lobby_select_deck");
		expect(payload).toEqual({ deck_id: 7 });
	});

	it("clears to custom with an empty payload", async () => {
		await storeLobby.clearDeck();

		const [action, payload] = lastCall();
		expect(action).toBe("lobby_clear_deck");
		expect(payload).toEqual({});
	});

	it("applies an inline deck without metadata", async () => {
		const payload = {
			base_deck: "uni:classic",
			mods: ["seven_zero", "uni"],
			overrides: { cards: { "uni:red": 4 }, settings: { "uni:starting_cards": 9 } }
		};

		await storeLobby.applyDeck(payload);

		const [action, sent] = lastCall();
		expect(action).toBe("lobby_apply_deck");
		expect(sent).toEqual(payload);
		expect(sent).not.toHaveProperty("name");
		expect(sent).not.toHaveProperty("visibility");
	});

	it("saves the lobby configuration with the typed name and description", async () => {
		await storeLobby.saveDeck("Chaos", "Seven-zero stack.");

		const [action, sent] = lastCall();
		expect(action).toBe("lobby_save_deck");
		expect(sent).toEqual({ name: "Chaos", description: "Seven-zero stack." });
	});

	it("keeps the missing mod ids of a refused save", async () => {
		emitAndWait.mockResolvedValueOnce(errorResponse("rule_not_owned", "seven_zero, draw_stacking"));

		const result = await storeLobby.saveDeck("Needs mods", "");

		expect(result).toEqual({
			ok: false,
			code: "rule_not_owned",
			detail: "seven_zero, draw_stacking"
		});
	});

	it("keeps the not-host code so the panel can explain it", async () => {
		emitAndWait.mockResolvedValueOnce(errorResponse("not_host"));

		const result = await storeLobby.selectDeck(7);

		expect(result).toEqual({ ok: false, code: "not_host", detail: "" });
	});

	it("never writes the lobby settings locally", async () => {
		const before = storeLobby.current;

		await storeLobby.applyDeck({
			base_deck: "uni:classic",
			mods: ["uni"],
			overrides: { cards: {}, settings: {} }
		});

		expect(storeLobby.current).toBe(before);
	});
});
