/**
 * @file session.ts
 * @brief Wires session-scoped stores to the end of a session.
 *
 * The stores are module singletons, so their contents outlive the session
 * that populated them unless something clears them. This module is the one
 * place that knows the full set.
 */

import { storeAuth } from "$stores/auth.svelte";
import { storeAvatar } from "$stores/avatar.svelte";
import { storeCatalog } from "$stores/catalog.svelte";
import { chatStore } from "$stores/chat.svelte";
import { storeCosmetics } from "$stores/cosmetics.svelte";
import { storeLobby } from "$stores/lobby.svelte";
import { storeGame } from "$stores/game.svelte";
import { storeNavigation } from "$stores/navigation.svelte";
import { storeShop } from "$stores/shop.svelte";
import { storeStats } from "$stores/stats.svelte";
import type { SessionStore } from "$stores/sessionStore";

const sessionStores: SessionStore[] = [
	chatStore,
	storeLobby,
	storeGame,
	storeStats,
	storeAvatar,
	storeCosmetics,
	storeShop,
	storeCatalog
];

let installed = false;

/** @brief Clears every account-scoped store. */
export function resetSessionStores(): void {
	for (const store of sessionStores) {
		try {
			store.reset();
		} catch (e) {
			console.error("Session store reset failed:", e);
		}
	}
}

/**
 * @brief Subscribes the session stores to the auth store's logout signal.
 * Idempotent: calling it more than once registers a single subscription.
 */
export function installSessionResets(): void {
	if (installed) return;
	installed = true;

	storeAuth.onBeforeLogout(async () => {
		// Logout is explicit, so it discards the match instead of asking the
		// leave guard. Clear it first: the intentional leave navigates away.
		if (storeGame.state !== null) {
			storeNavigation.setLeaveGuard(null);
			await storeGame.quitMatch();
		} else if (storeLobby.isInLobby) {
			storeNavigation.setLeaveGuard(null);
			await storeLobby.leave();
		}
	});

	storeAuth.onLoggedOut(resetSessionStores);
}
