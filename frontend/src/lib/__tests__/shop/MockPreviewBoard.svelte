<!-- Stands in for GameBoard in GamePreviewStage tests: records the preview
     prop and the table look the stage provides. -->
<script lang="ts">
	import { onDestroy, untrack } from "svelte";
	import { useCosmeticView } from "$lib/cosmetics/cosmeticView.svelte";
	import type { GameBoardPreview } from "$components/game/GameBoard.svelte";
	import { boardProbe } from "./boardProbe";

	let { preview }: { preview?: GameBoardPreview } = $props();

	const view = useCosmeticView();
	boardProbe.mounts += 1;
	boardProbe.preview = untrack(() => preview) ?? null;
	boardProbe.view = view;
	onDestroy(() => {
		boardProbe.unmounts += 1;
	});
</script>

<div data-testid="preview-board" data-playmat={view.look.playmat ?? ""}></div>
