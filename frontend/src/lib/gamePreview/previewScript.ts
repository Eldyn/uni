/**
 * @file previewScript.ts
 * @brief The scripted draw -> play -> win loop of a shop game preview.
 *
 * Each step is a next state plus the beats of that state. The beats are
 * built as raw `match_event` frames and mapped by the live mapper, so the
 * preview cannot drift from the wire schema. The driver applies a step as the
 * store does: the state first, then its beats.
 *
 * The win step carries no `is_over`/`winner`: the caller fires the win fx on
 * `onStep("win")`. A mock state that ended the match would make the board's
 * own win latch fire a second time.
 */
import type { Card, GamePlayer, GameState } from "$lib/stores/game.svelte";
import { mapMatchEventPacket, type MatchEventBeat } from "$lib/stores/matchEventMap";
import { TypeMap, ValueMap } from "$lib/generated/schemas";
import type { PreviewHandle } from "./previewSession";
import { withPlayableFlags } from "./previewMatch";

export const PREVIEW_DRAW_DELAY_MS = 1400;
export const PREVIEW_PLAY_DELAY_MS = 1600;
export const PREVIEW_WIN_DELAY_MS = 1800;
/** Time the emptied table holds after the win before the loop restarts. */
export const PREVIEW_LOOP_HOLD_MS = 1800;

export type PreviewStepKind = "draw" | "play" | "win";

export interface PreviewStep {
	kind: PreviewStepKind;
	delayMs: number;
	state: GameState;
	beats: MatchEventBeat[];
}

const DRAWN_CARD_VALUE = "7";
const COLOUR_COUNT = 4;

function rawFrame(sequence: number, id: string, payload: Record<string, unknown>) {
	return { action: "match_event", sequence, id, payload };
}

function mapped(raw: unknown): MatchEventBeat {
	const beat = mapMatchEventPacket(raw);
	if (beat === null) throw new Error("preview beat does not match the match_event schema");
	return beat;
}

function withLocal(
	state: GameState,
	localUsername: string,
	change: (player: GamePlayer) => GamePlayer
): GamePlayer[] {
	return state.players.map((player) =>
		player.username === localUsername ? change(player) : player
	);
}

function handOf(state: GameState, localUsername: string): Card[] {
	return state.players.find((player) => player.username === localUsername)?.hand ?? [];
}

function nextCardId(state: GameState): number {
	const handIds = state.players.flatMap((player) => (player.hand ?? []).map((card) => card.id));
	return Math.max(0, state.top_card?.id ?? 0, ...handIds) + 1;
}

/** A card of another colour than the active one, so the drawn card differs
 *  from the card the script plays. */
function drawnCard(state: GameState): Card {
	const activeIndex = Math.max(0, TypeMap.indexOf(state.active_type));
	return {
		id: nextCardId(state),
		type: TypeMap[(activeIndex + 1) % COLOUR_COUNT],
		value: ValueMap[ValueMap.indexOf(DRAWN_CARD_VALUE)]
	};
}

function drawStep(base: GameState, localUsername: string, sequence: number): PreviewStep {
	const card = drawnCard(base);
	const top = base.top_card!;
	const hand = withPlayableFlags([...handOf(base, localUsername), card], top, base.active_type);
	const state: GameState = {
		...base,
		players: withLocal(base, localUsername, (player) => ({
			...player,
			hand,
			card_count: hand.length
		})),
		draw_pile_size: Math.max(0, base.draw_pile_size - 1)
	};
	const beat = mapped(
		rawFrame(sequence, "cards_drawn", {
			target: localUsername,
			count: 1,
			hand_size_after: hand.length,
			from_debt: false,
			source_pile: "draw",
			cards: [card.id]
		})
	);
	return { kind: "draw", delayMs: PREVIEW_DRAW_DELAY_MS, state, beats: [beat] };
}

function playStep(previous: GameState, localUsername: string, sequence: number): PreviewStep {
	const hand = handOf(previous, localUsername);
	const handIndex = hand.findIndex((card) => card.can_play === true);
	if (handIndex < 0) throw new Error("preview hand holds no playable card");
	const played = hand[handIndex];
	const { can_play: _playable, ...discarded } = played;
	const rest = withPlayableFlags(
		hand.filter((_, index) => index !== handIndex),
		discarded,
		discarded.type
	);
	const state: GameState = {
		...previous,
		active_type: discarded.type,
		top_card: discarded,
		players: withLocal(previous, localUsername, (player) => ({
			...player,
			hand: rest,
			card_count: rest.length
		})),
		discard_pile_size: (previous.discard_pile_size ?? 0) + 1,
		last_play: { player: localUsername, hand_index: handIndex }
	};
	const beat = mapped(
		rawFrame(sequence, "card_played", {
			player: localUsername,
			card: played.id,
			from_zone_ordinal: handIndex
		})
	);
	return { kind: "play", delayMs: PREVIEW_PLAY_DELAY_MS, state, beats: [beat] };
}

function winStep(previous: GameState, localUsername: string): PreviewStep {
	const state: GameState = {
		...previous,
		players: withLocal(previous, localUsername, (player) => ({
			...player,
			hand: [],
			card_count: 0
		}))
	};
	return { kind: "win", delayMs: PREVIEW_WIN_DELAY_MS, state, beats: [] };
}

/** @returns The draw, play and win steps that follow `base`. */
export function buildPreviewSteps(base: GameState, localUsername: string): PreviewStep[] {
	const draw = drawStep(base, localUsername, 1);
	const play = playStep(draw.state, localUsername, 2);
	return [draw, play, winStep(play.state, localUsername)];
}

type TimerId = ReturnType<typeof setTimeout> | number;

export interface PreviewDriverOptions {
	handle: PreviewHandle;
	/** The state the loop returns to after the win hold. */
	base: GameState;
	steps: PreviewStep[];
	emitBeat: (beat: MatchEventBeat) => void;
	onStep?: (kind: PreviewStepKind) => void;
	/** Called once when the driver stops because a real match took the store. */
	onInactive?: () => void;
	setTimer?: (callback: () => void, delayMs: number) => TimerId;
	clearTimer?: (id: TimerId) => void;
	now?: () => number;
}

export interface PreviewDriver {
	start(): void;
	pause(): void;
	resume(): void;
	stop(): void;
}

export function createPreviewDriver(options: PreviewDriverOptions): PreviewDriver {
	const setTimer = options.setTimer ?? ((callback, delayMs) => setTimeout(callback, delayMs));
	const clearTimer = options.clearTimer ?? ((id) => clearTimeout(id));
	const now = options.now ?? (() => Date.now());
	const { handle, steps } = options;

	let status: "idle" | "running" | "paused" | "stopped" = "idle";
	/** Index of the next step; `steps.length` stands for the loop reset. */
	let nextIndex = 0;
	let timer: TimerId | null = null;
	let scheduledAt = 0;
	let remainingMs = 0;

	const delayOf = (index: number) =>
		index < steps.length ? steps[index].delayMs : PREVIEW_LOOP_HOLD_MS;

	function clearPending(): void {
		if (timer !== null) clearTimer(timer);
		timer = null;
	}

	function schedule(delayMs: number): void {
		remainingMs = delayMs;
		scheduledAt = now();
		timer = setTimer(fire, delayMs);
	}

	function endInactive(): void {
		const wasLive = status === "running" || status === "paused";
		stop();
		if (wasLive) options.onInactive?.();
	}

	function fire(): void {
		timer = null;
		if (status !== "running") return;
		if (!handle.active) {
			endInactive();
			return;
		}
		if (nextIndex >= steps.length) {
			handle.setState(options.base);
			nextIndex = 0;
		} else {
			const step = steps[nextIndex];
			handle.setState(step.state);
			for (const beat of step.beats) options.emitBeat(beat);
			options.onStep?.(step.kind);
			nextIndex++;
		}
		schedule(delayOf(nextIndex));
	}

	function start(): void {
		if (status === "running" || status === "paused") return;
		if (!handle.active) {
			endInactive();
			return;
		}
		status = "running";
		nextIndex = 0;
		schedule(delayOf(0));
	}

	function pause(): void {
		if (status !== "running") return;
		clearPending();
		remainingMs = Math.max(0, remainingMs - (now() - scheduledAt));
		status = "paused";
	}

	function resume(): void {
		if (status !== "paused") return;
		if (!handle.active) {
			endInactive();
			return;
		}
		status = "running";
		schedule(remainingMs);
	}

	function stop(): void {
		clearPending();
		status = "stopped";
	}

	return { start, pause, resume, stop };
}
