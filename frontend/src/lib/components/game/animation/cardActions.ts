/**
 * @file cardActions.ts
 * @brief The two pointer gestures every card carries, one stable bundle per
 * registry entry.
 *
 * The registry builds one bundle per card id (see CardRegistry's action
 * cache), so the card mesh receives the same function identities for as long
 * as the card exists. Each call looks the live handle up, so a bundle cannot
 * go stale.
 */

import { isInspectable } from "./inspectable";
import type { CardRegistry } from "./cardRegistry.svelte";
import { storeCardDetail } from "$stores/cardDetail.svelte";

export interface CardActions {
	/** Right-click (and touch long-press) opens the card detail popover. */
	inspect(event: unknown): void;
	/** Touch down: starts the long-press timer for the detail popover. */
	press(event: unknown): void;
	/** Drops a pending long-press timer. */
	dispose(): void;
}

// Touch long-press: how long the finger must rest, and how far it may drift
// before the press counts as a drag/scroll instead.
const LONG_PRESS_MS = 450;
const LONG_PRESS_MOVE_PX = 8;

export function createCardActions(registry: CardRegistry, cardId: string): CardActions {
	let pressTimer: ReturnType<typeof setTimeout> | null = null;
	let pressX = 0;
	let pressY = 0;

	function clearPress(): void {
		if (pressTimer !== null) clearTimeout(pressTimer);
		pressTimer = null;
		window.removeEventListener("pointermove", onPressMove);
		window.removeEventListener("pointerup", clearPress);
		window.removeEventListener("pointercancel", clearPress);
	}

	function onPressMove(event: PointerEvent): void {
		if (Math.hypot(event.clientX - pressX, event.clientY - pressY) > LONG_PRESS_MOVE_PX) {
			clearPress();
		}
	}

	function openFromLongPress(): void {
		const handle = registry.handleFor(cardId);
		const x = pressX;
		const y = pressY;
		clearPress();
		if (!handle) return;
		// Marked before opening so the release that follows can be swallowed by
		// the hand gesture / discard confirm instead of firing a play.
		storeCardDetail.markLongPress();
		storeCardDetail.open(handle.card, x, y);
	}

	return {
		inspect(event: unknown): void {
			const e = event as { nativeEvent?: MouseEvent; stopPropagation?: () => void };
			// Suppress the browser menu and, via Threlte's stopPropagation, every
			// lower card in the same ray so only the topmost one opens.
			e.nativeEvent?.preventDefault();
			e.stopPropagation?.();
			const handle = registry.handleFor(cardId);
			if (!handle || !isInspectable(handle, registry.isInTransit(cardId))) return;
			storeCardDetail.open(handle.card, e.nativeEvent?.clientX ?? 0, e.nativeEvent?.clientY ?? 0);
		},

		press(event: unknown): void {
			// A fresh press can never be the tail of an earlier long-press.
			storeCardDetail.resetLongPress();

			const native = (event as { nativeEvent?: PointerEvent }).nativeEvent;
			if (!native || native.pointerType !== "touch") return;
			const handle = registry.handleFor(cardId);
			if (!handle || !isInspectable(handle, registry.isInTransit(cardId))) return;
			// Dispatch reaches every card under the finger, topmost first; keep the
			// first one and ignore the occluded rest.
			if (pressTimer !== null) return;

			pressX = native.clientX;
			pressY = native.clientY;
			window.addEventListener("pointermove", onPressMove, { passive: true });
			window.addEventListener("pointerup", clearPress);
			window.addEventListener("pointercancel", clearPress);
			pressTimer = setTimeout(openFromLongPress, LONG_PRESS_MS);
		},

		dispose(): void {
			clearPress();
		}
	};
}
