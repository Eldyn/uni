/**
 * @file playerProfile.svelte.ts
 * @brief Which player's profile card is open. The card is a modal over the
 * current screen, so opening it adds no navigation history entry.
 */
class PlayerProfileStore {
	/** Username shown in the card, or null while it is closed. */
	username = $state<string | null>(null);

	open(username: string): void {
		this.username = username;
	}

	close(): void {
		this.username = null;
	}
}

export const storePlayerProfile = new PlayerProfileStore();
