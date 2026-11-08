import { describe, it, expect } from "vitest";
import { buildPreviewMatch, PREVIEW_HAND_SIZE } from "$lib/gamePreview/previewMatch";

describe("buildPreviewMatch", () => {
	it("seats the local player and two bots", () => {
		const state = buildPreviewMatch("alice");

		expect(state.players).toHaveLength(3);
		expect(state.players[0]).toMatchObject({ username: "alice", is_bot: false });
		expect(state.players.slice(1).every((player) => player.is_bot)).toBe(true);
		expect(new Set(state.players.map((player) => player.username)).size).toBe(3);
	});

	it("deals five cards to the local hand only", () => {
		const state = buildPreviewMatch("alice");
		const [local, ...bots] = state.players;

		expect(PREVIEW_HAND_SIZE).toBe(5);
		expect(local.hand).toHaveLength(5);
		expect(local.card_count).toBe(5);
		expect(bots.every((bot) => bot.hand === undefined && bot.card_count > 0)).toBe(true);
	});

	it("gives the local player the turn and leaves the match running", () => {
		const state = buildPreviewMatch("alice");

		expect(state.current_turn).toBe("alice");
		expect(state.is_over).toBeUndefined();
		expect(state.winner).toBeUndefined();
		expect(state.pendingPlayDrawn).toBeNull();
		expect(state.pending_draws).toBe(0);
		expect(state.draw_pile_size).toBeGreaterThan(0);
	});

	it("keeps a bot name apart from the local name", () => {
		const first = buildPreviewMatch("alice");
		const botName = first.players[1].username;
		const clash = buildPreviewMatch(botName);

		expect(new Set(clash.players.map((player) => player.username)).size).toBe(3);
	});

	it("is deterministic for a seed", () => {
		expect(buildPreviewMatch("alice", 7)).toEqual(buildPreviewMatch("alice", 7));
		expect(buildPreviewMatch("alice", 7)).not.toEqual(buildPreviewMatch("alice", 8));
	});

	it("always holds a card that answers the top card", () => {
		for (let seed = 0; seed < 50; seed++) {
			const state = buildPreviewMatch("alice", seed);
			const top = state.top_card!;
			const hand = state.players[0].hand!;
			const matching = hand.filter(
				(card) => card.type === state.active_type || card.value === top.value
			);

			expect(top.type).toBe(state.active_type);
			expect(matching.length).toBeGreaterThan(0);
			expect(matching.every((card) => card.can_play === true)).toBe(true);
		}
	});

	it("gives every card a unique id", () => {
		const state = buildPreviewMatch("alice", 3);
		const ids = [...state.players[0].hand!.map((card) => card.id), state.top_card!.id];

		expect(new Set(ids).size).toBe(ids.length);
	});
});
