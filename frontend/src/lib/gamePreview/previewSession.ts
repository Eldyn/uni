/**
 * @file previewSession.ts
 * @brief Borrows the game store for a shop game preview.
 *
 * A handle owns one preview generation. Once a real match frame, a logout
 * reset or a later preview replaced that generation, the handle is inactive:
 * it cannot write state and its release cannot end anything.
 */
import { storeGame, type GameState } from "$lib/stores/game.svelte";

export interface PreviewHandle {
	readonly active: boolean;
	setState(next: GameState): void;
	release(): void;
}

/** @returns A handle, or null when a real match or another preview is present. */
export function acquirePreview(state: GameState): PreviewHandle | null {
	if (!storeGame.beginPreview(state)) return null;
	const generation = storeGame.previewGeneration;
	const owns = () => storeGame.isPreview && storeGame.previewGeneration === generation;

	return {
		get active() {
			return owns();
		},
		setState(next) {
			if (owns()) storeGame.setPreviewState(next);
		},
		release() {
			if (owns()) storeGame.endPreview();
		}
	};
}
