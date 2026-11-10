/**
 * @file contentUpdate.svelte.ts
 * @brief Tells the player a newer shop content version is waiting.
 * The live loader announces a downloaded version here. The running session
 * never switches to it: the player refreshes to load it.
 */

export interface ContentUpdateOptions {
	/** Reloads the page. Injectable so tests do not navigate. */
	reload?: () => void;
}

export class ContentUpdateStore {
	/** True once a version newer than the running one is stored. */
	available = $state(false);

	/** The newest announced content version, 0 before any. */
	version = $state(0);

	#dismissedVersion = $state(0);
	#reload: () => void;

	constructor(options: ContentUpdateOptions = {}) {
		this.#reload = options.reload ?? (() => location.reload());
	}

	/** Whether the notice should show: an update exists and was not dismissed. */
	get visible(): boolean {
		return this.available && this.version > this.#dismissedVersion;
	}

	/** Record a downloaded version. An older or equal one changes nothing. */
	announce(version: number): void {
		if (version <= this.version) return;
		this.version = version;
		this.available = true;
	}

	/** Hide the notice until a newer version is announced. */
	dismiss(): void {
		this.#dismissedVersion = this.version;
	}

	/** Reload the page so startup installs the stored version. */
	refresh(): void {
		this.#reload();
	}

	/** Forget everything, as at page load. */
	reset(): void {
		this.available = false;
		this.version = 0;
		this.#dismissedVersion = 0;
	}
}

export const storeContentUpdate = new ContentUpdateStore();
