/**
 * @file session.ts
 * @brief Wires session-scoped stores to the start and end of a session.
 *
 * The stores are module singletons, so their contents outlive the session
 * that populated them unless something clears them. This module is the one
 * place that knows the full set and the identity each belongs to.
 */

import { storeAuth } from "$stores/auth.svelte";
import { storeAvatar } from "$stores/avatar.svelte";
import { storeCatalog } from "$stores/catalog.svelte";
import { chatStore } from "$stores/chat.svelte";
import { storeCosmetics } from "$stores/cosmetics.svelte";
import { storeDecks } from "$stores/decksStore.svelte";
import { storeLobby } from "$stores/lobby.svelte";
import { storeGame } from "$stores/game.svelte";
import { storeNavigation } from "$stores/navigation.svelte";
import { storeShop } from "$stores/shop.svelte";
import { storeStats } from "$stores/stats.svelte";
import { storeWorkshop } from "$stores/workshopStore.svelte";
import { storeWorkshopModeration } from "$stores/workshopModerationStore.svelte";
import type { SessionStore } from "$stores/sessionStore";

const sessionStores: SessionStore[] = [
	chatStore,
	storeLobby,
	storeGame,
	storeStats,
	storeAvatar,
	storeCosmetics,
	storeShop,
	storeCatalog,
	storeWorkshop,
	storeWorkshopModeration,
	storeDecks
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
 * @brief The identity the session-scoped stores currently belong to.
 *
 * Accounts are keyed by username so account A to account B is a change; a
 * guest session is distinct from an anonymous one even if names collide.
 */
export function sessionIdentity(): string {
	if (storeAuth.isLoggedIn) return `account:${storeAuth.username}`;
	if (storeAuth.isGuest) return `guest:${storeAuth.username}`;
	return "anonymous";
}

/**
 * @brief Loads the account-scoped data a cold start loads: the avatar,
 * equipped cosmetics and economy. Guests and anonymous visitors have none.
 */
export async function hydrateSessionStores(): Promise<void> {
	if (!storeAuth.isLoggedIn) return;

	if (storeAvatar.loadout === null && storeAvatar.status === "idle") {
		await storeAvatar.fetchMine();
	}

	if (storeCosmetics.status === "idle") {
		await storeCosmetics.fetch();
	}

	if (storeShop.status === "idle") {
		await storeShop.fetchMine();
	}
}

/**
 * @brief Moves the session stores from `previousKey` to the current identity.
 *
 * On a real change the old account's state is reset before the new identity
 * is hydrated; an unchanged identity is a no-op, so re-running the caller
 * cannot start a refetch storm. The first call (`previousKey === null`) is
 * the cold start: account stores hydrate as-is, while a guest/anonymous
 * start still clears anything a previous render left behind.
 * @returns The identity the stores now belong to.
 */
export async function syncSessionStores(previousKey: string | null): Promise<string> {
	const key = sessionIdentity();
	if (key === previousKey) return key;

	if (previousKey !== null || !storeAuth.isLoggedIn) {
		resetSessionStores();
	}
	await hydrateSessionStores();
	return key;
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
		if (storeGame.inMatch) {
			storeNavigation.setLeaveGuard(null);
			await storeGame.quitMatch();
		} else if (storeLobby.isInLobby) {
			storeNavigation.setLeaveGuard(null);
			await storeLobby.leave();
		}
	});

	storeAuth.onLoggedOut(resetSessionStores);
}
