/**
 * @file reactiveNavigation.svelte.ts
 * @brief Reactive stand-in for `storeNavigation` in shell component tests.
 *
 * The shell reacts to screen changes, so the test double must be
 * signal-backed: a plain object would never re-run its effects when
 * `current` changes.
 */

import { vi } from "vitest";
import type { AppScreen } from "$stores/navigation.svelte";

const DEFAULT_SCREEN: AppScreen = "lobbies";

const state = $state<{ current: AppScreen }>({ current: DEFAULT_SCREEN });

export const navigationMock = {
	get current(): AppScreen {
		return state.current;
	},
	set current(value: AppScreen) {
		state.current = value;
	},
	goto: vi.fn(() => true),
	openSettings: vi.fn()
};

/** @brief Restores the default screen between tests. */
export function resetReactiveNavigation(): void {
	state.current = DEFAULT_SCREEN;
	navigationMock.goto.mockReset().mockReturnValue(true);
	navigationMock.openSettings.mockReset();
}
