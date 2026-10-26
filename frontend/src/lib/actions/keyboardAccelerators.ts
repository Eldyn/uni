/**
 * @file keyboardAccelerators.ts
 * @brief Desktop single-key navigation accelerators.
 * Active only when focus is outside a text input and no modal is open.
 */
import { storeNavigation } from "$stores/navigation.svelte";
import { storeModal } from "$stores/modal.svelte";
import { storeLobby } from "$stores/lobby.svelte";
import { storeGame } from "$stores/game.svelte";
import { storeMenu } from "$stores/menu.svelte";
import { chatStore } from "$stores/chat.svelte";
import { storeShopSpace } from "$stores/shopSpace.svelte";
import { storeNavContext } from "$stores/navContext.svelte";
import type { AppScreen } from "$stores/navigation.svelte";

export type AcceleratorId = "home" | "browse" | "decks" | "shop" | "profile" | "chat" | "menu";

/**
 * Accelerator key per destination. The sidebar destinations (home/browse/
 * decks/shop/menu) use plain digits so the shortcut is locale-invariant and
 * doesn't depend on which letter happens to appear in the localized label.
 * "profile" and "chat" are icon-only / avatar entry points with no visible
 * label, so they keep a mnemonic letter.
 */
const ACCELERATOR_KEYS: Record<AcceleratorId, string> = {
	home: "1",
	browse: "2",
	decks: "3",
	shop: "4",
	menu: "5",
	profile: "P",
	chat: "C"
};

/** Returns the accelerator key for `id`. */
export function acceleratorKey(id: AcceleratorId): string {
	return ACCELERATOR_KEYS[id];
}

// Shop reopens whichever shop-space tab was used last, like the rail's Shop link.
const SCREEN_BY_ACCELERATOR: Partial<Record<AcceleratorId, () => AppScreen>> = {
	home: () => "main",
	browse: () => "lobbies",
	decks: () => "decks",
	shop: () => storeShopSpace.lastTab,
	profile: () => "profile"
};

/** Resolves a pressed (lowercased) key to a screen. */
function screenForKey(key: string): AppScreen | undefined {
	for (const id of Object.keys(SCREEN_BY_ACCELERATOR) as AcceleratorId[]) {
		if (ACCELERATOR_KEYS[id].toLowerCase() === key) return SCREEN_BY_ACCELERATOR[id]?.();
	}
	return undefined;
}

const TEXT_INPUT_TAGS = new Set(["INPUT", "TEXTAREA", "SELECT"]);

function isTextInput(target: EventTarget | null): boolean {
	if (!(target instanceof HTMLElement)) return false;
	if (TEXT_INPUT_TAGS.has(target.tagName)) return true;
	return target.isContentEditable;
}

const BOTTOM_BAR_QUERY = "(max-width: 767px) and (min-height: 600px)";

// A screen nav context replaces the phone bottom bar, Menu included, so the
// grid it would open has no visible entry point to close it from.
function isMenuHidden(): boolean {
	return storeNavContext.current !== undefined && window.matchMedia(BOTTOM_BAR_QUERY).matches;
}

function onKeydown(event: KeyboardEvent): void {
	if (storeModal.isAnyOpen) return;
	if (isTextInput(event.target)) return;
	if (event.metaKey || event.ctrlKey || event.altKey) return;

	if (event.key === "Escape") {
		if (storeLobby.isInLobby || storeGame.state !== null) {
			storeNavigation.openSettings();
		}
		return;
	}

	// A game prompt or response window owns the keyboard while it is open.
	// Firing a screen shortcut here would yank the player out of the match
	// mid-answer; Escape above stays available.
	if (storeGame.activePrompt !== null || storeGame.activeWindow !== null) return;

	const key = event.key.toLowerCase();

	// K keeps the held draw. keepDrawn() itself no-ops unless the local player
	// owns the live decision, so this is safe to route unconditionally whenever
	// no prompt/window/modal owns the keyboard (the guards above already apply).
	if (key === "k") {
		storeGame.keepDrawn();
		return;
	}

	if (key === "c") {
		chatStore.open();
		return;
	}

	// Key 5 no longer goes to a screen: it toggles the Menu tile grid.
	if (key === ACCELERATOR_KEYS.menu.toLowerCase()) {
		if (!isMenuHidden()) storeMenu.toggle();
		return;
	}

	const screen = screenForKey(key);
	if (screen) {
		storeNavigation.goto(screen);
	}
}

/**
 * @brief Installs the document-level keydown listener. Call once from a
 * persistent mount point (ShellFrame.svelte) and invoke the returned
 * cleanup on teardown.
 */
export function initKeyboardAccelerators(): () => void {
	document.addEventListener("keydown", onKeydown);
	return () => document.removeEventListener("keydown", onKeydown);
}
