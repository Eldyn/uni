/**
 * @file collectionNavigation.svelte.ts
 * @brief Stand-in for `storeNavigation` in the My Collection screen tests.
 *
 * The screen reacts to a wardrobe request made while it is open, so the
 * request counter is signal-backed; a plain object would never re-run the
 * screen's effect.
 */

import { vi } from "vitest";
import type { AvatarSlot } from "$lib/avatar/types";

const state = $state<{ request: number; slot: AvatarSlot | null }>({ request: 0, slot: null });

export const collectionNavigationMock = {
	get wardrobeRequest(): number {
		return state.request;
	},
	goto: vi.fn(),
	gotoAuth: vi.fn(),
	back: vi.fn(),
	setLeaveGuard: vi.fn(),
	consumeWardrobeSlot: vi.fn((): AvatarSlot | null => {
		const slot = state.slot;
		state.slot = null;
		return slot;
	}),
	/** Mirrors the real `openWardrobe` minus the screen change. */
	openWardrobe(slot: AvatarSlot | null = null): void {
		state.slot = slot;
		state.request++;
	}
};

/** @brief Restores an empty request and fresh spies between tests. */
export function resetCollectionNavigation(): void {
	state.slot = null;
	collectionNavigationMock.goto.mockReset();
	collectionNavigationMock.gotoAuth.mockReset();
	collectionNavigationMock.back.mockReset();
	collectionNavigationMock.consumeWardrobeSlot.mockClear();
}
