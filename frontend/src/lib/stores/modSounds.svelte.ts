/**
 * @file modSounds.svelte.ts
 * @brief The reactive face of the match-only mod sound registry.
 *
 * `revision` changes when a cue finishes loading, fails, or when a new `defs`
 * installs (or clears) the registry. Readers track it so the player sees the
 * dynamic definitions.
 */

import { ModSounds, type ModSoundCue } from "$lib/audio/modSounds";
import type { SfxDef } from "$data/audioCatalogs";

async function fetchSoundBytes(url: string): Promise<ArrayBuffer> {
	const response = await fetch(url, { credentials: "omit" });
	if (!response.ok) throw new Error(`HTTP ${response.status}`);
	return response.arrayBuffer();
}

class StoreModSounds {
	/** Changes when a cue may have become playable or was dropped. */
	revision = $state(0);

	#layer = new ModSounds({
		fetchBytes: fetchSoundBytes,
		onChange: () => {
			this.revision += 1;
		}
	});

	/** Installs the sounds listing of a `defs` packet. Replaces the registry. */
	ingestDefs(payload: unknown): void {
		this.#layer.ingestDefs(payload);
		this.revision += 1;
	}

	/** Drops the registry and unloads every mod blob. */
	clear(): void {
		this.#layer.clear();
		this.revision += 1;
	}

	/** The runtime definition once the bytes are ready; undefined while loading. */
	definitionFor(id: string): SfxDef | undefined {
		void this.revision;
		return this.#layer.definitionFor(id);
	}

	has(id: string): boolean {
		void this.revision;
		return this.#layer.has(id);
	}

	failed(id: string): boolean {
		void this.revision;
		return this.#layer.failed(id);
	}

	/** Starts the lazy fetch of a cue; the shot that triggered it is dropped. */
	load(id: string): void {
		this.#layer.load(id);
	}

	/** The cue listing, for tests and prefetch consumers. */
	cue(id: string): ModSoundCue | undefined {
		void this.revision;
		return this.#layer.cue(id);
	}

	prefetch(ids: Iterable<string>): void {
		void this.#layer.prefetch(ids);
	}
}

export const storeModSounds = new StoreModSounds();
