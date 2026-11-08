/**
 * @file fxHooks.ts
 * @brief The seam for cosmetic fx items (`fx_draw`, `fx_win`). The game fires
 * a kind on the local draw beat and on a local win; the fx item in the table
 * look picks the handler. v1 ships no fx items and registers no handlers, so
 * every fire is a no-op.
 */

import type { FxSlot } from "$lib/avatar/types";
import type { MatchEventBeat } from "$stores/matchEventMap";
import type { CosmeticView } from "./cosmeticView.svelte";

export type FxKind = "draw" | "win";

export interface FxContext {
	itemId: string;
	beat?: MatchEventBeat;
}

export type FxHandler = (context: FxContext) => void;

const FX_SLOT_OF_KIND: Record<FxKind, FxSlot> = { draw: "fx_draw", win: "fx_win" };

const handlers = new Map<string, FxHandler>();

function handlerKey(itemId: string, kind: FxKind): string {
	return `${kind}:${itemId}`;
}

/**
 * @brief Registers the handler that plays `kind` for the fx item `itemId`.
 * A later registration for the same item and kind replaces the earlier one.
 * @returns A function that removes this registration (and only this one).
 */
export function registerFxHandler(itemId: string, kind: FxKind, handler: FxHandler): () => void {
	const key = handlerKey(itemId, kind);
	handlers.set(key, handler);
	return () => {
		if (handlers.get(key) === handler) handlers.delete(key);
	};
}

/**
 * @brief Plays the fx `kind` of the fx item in `view`'s look.
 * A handler that throws is contained: a cosmetic must never break a match.
 * @returns True when a handler ran; false for no item, no handler or a throw.
 */
export function fireCosmeticFx(
	kind: FxKind,
	view: CosmeticView,
	context: { beat?: MatchEventBeat } = {}
): boolean {
	const itemId = view.look[FX_SLOT_OF_KIND[kind]];
	if (itemId === null) return false;
	const handler = handlers.get(handlerKey(itemId, kind));
	if (handler === undefined) return false;
	try {
		handler({ ...context, itemId });
		return true;
	} catch (error) {
		console.warn(`fxHooks: the ${kind} fx of "${itemId}" failed`, error);
		return false;
	}
}

interface MatchEndState {
	is_over?: boolean;
	mode?: string;
	winner?: string;
}

/**
 * @brief Whether `username` won the finished match, by the same rule as the
 * end popup: a race wins by the race outcome, any other mode by `winner`.
 */
export function didLocalPlayerWin(
	state: MatchEndState | null,
	username: string,
	raceOutcome: "win" | "lose" | null
): boolean {
	if (state?.is_over !== true) return false;
	if (state.mode === "race") return raceOutcome === "win";
	return state.winner !== undefined && state.winner === username;
}

/**
 * @brief Turns a "has the local player won" signal into one `onWin` call per
 * win: it fires when the signal turns true and re-arms when it turns false.
 */
export function createWinFxLatch(onWin: () => void): (won: boolean) => void {
	let fired = false;
	return (won) => {
		if (!won) {
			fired = false;
			return;
		}
		if (fired) return;
		fired = true;
		onWin();
	};
}
