import type { GameBoardPreview } from "$components/game/GameBoard.svelte";
import type { CosmeticView } from "$lib/cosmetics/cosmeticView.svelte";

/** What the mocked GameBoard saw, shared between the mock and the test. */
export const boardProbe = {
	mounts: 0,
	unmounts: 0,
	preview: null as GameBoardPreview | null,
	view: null as CosmeticView | null,
	reset() {
		this.mounts = 0;
		this.unmounts = 0;
		this.preview = null;
		this.view = null;
	}
};
