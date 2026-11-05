import type { TableLook } from "$lib/cosmetics/cosmeticView.svelte";

export interface StageProps {
	override: Partial<TableLook>;
	posterUrl: string | null;
	label: string;
}

/** What the mocked GamePreviewStage saw, shared between the mock and the test. */
export const stageProbe = {
	mounts: 0,
	unmounts: 0,
	/** The props of each mounted stage, newest last. */
	live: [] as StageProps[],
	reset() {
		this.mounts = 0;
		this.unmounts = 0;
		this.live = [];
	},
	get latest(): StageProps | undefined {
		return this.live.at(-1);
	}
};
