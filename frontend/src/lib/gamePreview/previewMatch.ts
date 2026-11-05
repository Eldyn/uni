/**
 * @file previewMatch.ts
 * @brief The mock match a shop game preview shows: the signed-in player and
 * two bots, five cards in hand, the local player's turn. Pure and seeded, so
 * the same seed always deals the same table.
 */
import { TypeMap, ValueMap } from "$lib/generated/schemas";
import type { Card, GamePlayer, GameState } from "$lib/stores/game.svelte";

export const PREVIEW_HAND_SIZE = 5;
export const PREVIEW_DEFAULT_SEED = 1;

/** Ids far above a real match's packed ids, as in the dev fixture. */
export const PREVIEW_FIRST_CARD_ID = 61000;

const BOT_NAMES = ["Pip", "Nova", "Otto", "Kim"];
const BOT_COUNT = 2;
const BOT_HAND_SIZES = [4, 6];
const DRAW_PILE_SIZE = 40;

/** Indices 0-3 of `TypeMap` are the playable colours; 4 is "white". */
const COLOUR_COUNT = 4;
/** Indices 0-9 of `ValueMap` are the number values. */
const NUMBER_VALUE_COUNT = 10;

/** mulberry32: a small seeded stream of numbers in [0, 1). */
function seededRandom(seed: number): () => number {
	let state = seed >>> 0;
	return () => {
		state = (state + 0x6d2b79f5) >>> 0;
		let mixed = Math.imul(state ^ (state >>> 15), 1 | state);
		mixed = (mixed + Math.imul(mixed ^ (mixed >>> 7), 61 | mixed)) ^ mixed;
		return ((mixed ^ (mixed >>> 14)) >>> 0) / 4294967296;
	};
}

function pick<T>(random: () => number, items: readonly T[], count = items.length): T {
	return items[Math.floor(random() * count)];
}

/** Number cards only: a wild or an action card would ask for a choice or
 *  move the turn, which the scripted loop does not show. */
export function previewCard(random: () => number, id: number): Card {
	return {
		id,
		type: pick(random, TypeMap, COLOUR_COUNT),
		value: pick(random, ValueMap, NUMBER_VALUE_COUNT)
	};
}

export function canAnswer(card: Card, top: Card, activeType: string): boolean {
	return card.type === "white" || card.type === activeType || card.value === top.value;
}

export function withPlayableFlags(hand: Card[], top: Card, activeType: string): Card[] {
	return hand.map((card) => ({ ...card, can_play: canAnswer(card, top, activeType) }));
}

function botNames(localUsername: string): string[] {
	return BOT_NAMES.filter((name) => name !== localUsername).slice(0, BOT_COUNT);
}

/**
 * @param localUsername The signed-in player, seated at seat 0 so the game's
 *   local-player rules (hand, draw fx) apply to them.
 * @returns A running match state whose local hand always holds a card that
 *   answers the top card.
 */
export function buildPreviewMatch(
	localUsername: string,
	seed: number = PREVIEW_DEFAULT_SEED
): GameState {
	const random = seededRandom(seed);
	let nextId = PREVIEW_FIRST_CARD_ID;

	const hand = Array.from({ length: PREVIEW_HAND_SIZE }, () => previewCard(random, nextId++));
	const top = previewCard(random, nextId++);
	const activeType = top.type;

	if (!hand.some((card) => canAnswer(card, top, activeType))) {
		const slot = Math.floor(random() * hand.length);
		hand[slot] = { ...hand[slot], type: activeType };
	}

	const players: GamePlayer[] = [
		{
			username: localUsername,
			card_count: hand.length,
			hand: withPlayableFlags(hand, top, activeType),
			is_bot: false
		},
		...botNames(localUsername).map((username, index) => ({
			username,
			card_count: BOT_HAND_SIZES[index],
			is_bot: true
		}))
	];

	return {
		active_type: activeType,
		current_turn: localUsername,
		play_direction: 1,
		top_card: top,
		players,
		pending_draws: 0,
		pendingPlayDrawn: null,
		draw_pile_size: DRAW_PILE_SIZE,
		discard_pile_size: 1
	};
}
