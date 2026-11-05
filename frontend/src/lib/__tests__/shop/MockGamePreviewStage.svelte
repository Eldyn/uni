<!-- Stands in for GamePreviewStage in item view and collection tests: records
     each mounted stage and keeps its props current. -->
<script lang="ts">
	import { onDestroy } from "svelte";
	import type { TableLook } from "$lib/cosmetics/cosmeticView.svelte";
	import { stageProbe, type StageProps } from "./stageProbe";

	let {
		override,
		posterUrl,
		label
	}: { override: Partial<TableLook>; posterUrl: string | null; label: string } = $props();

	const entry: StageProps = {
		get override() {
			return override;
		},
		get posterUrl() {
			return posterUrl;
		},
		get label() {
			return label;
		}
	};
	stageProbe.mounts += 1;
	stageProbe.live.push(entry);
	onDestroy(() => {
		stageProbe.unmounts += 1;
		stageProbe.live = stageProbe.live.filter((other) => other !== entry);
	});
</script>

<div
	class="game-preview-stage"
	data-testid="game-preview-stage"
	role="img"
	aria-label={label}
	data-override={JSON.stringify(override)}
	data-poster={posterUrl ?? ""}
></div>
