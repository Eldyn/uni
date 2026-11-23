<!-- The live board of a preview: the real GameBoard on a scripted beat source,
     drawn under the preview's own table look. The provider sits here, at the
     board boundary, so a board mounted through any frame (the stage now, a
     different frame later) reads the previewed cosmetics rather than the
     equipped ones. The caller keeps the one canvas and the one preview lease. -->
<script lang="ts">
	import { untrack } from "svelte";
	import GameBoard, { type GameBoardPreview } from "$components/game/GameBoard.svelte";
	import { provideCosmeticView, type CosmeticView } from "$lib/cosmetics/cosmeticView.svelte";

	let {
		view,
		beats
	}: {
		/** The table look the preview stands in for, equipped slots filled in. */
		view: CosmeticView;
		/** The scripted beats the board replays; it never reads the match feeds. */
		beats: GameBoardPreview;
	} = $props();

	// INFO: the object stays the provider; its getter reads the override on
	// every access, so the board follows a change without a new context.
	provideCosmeticView(untrack(() => view));
</script>

<GameBoard preview={beats} />
