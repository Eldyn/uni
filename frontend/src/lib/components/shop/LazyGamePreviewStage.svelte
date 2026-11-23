<!-- Loads the game preview stage on first use, so the Shop and My Collection
     chunks do not carry the game board. Until the stage module is ready (or
     when it fails to load) the slot shows the still poster. -->
<script lang="ts" module>
	type StageModule = typeof import("$components/shop/GamePreviewStage.svelte");

	let stageModule: Promise<StageModule> | null = null;

	function loadStage(): Promise<StageModule> {
		stageModule ??= import("$components/shop/GamePreviewStage.svelte").catch((error: unknown) => {
			stageModule = null;
			throw error;
		});
		return stageModule;
	}
</script>

<script lang="ts">
	import PreviewPoster from "$components/shop/PreviewPoster.svelte";
	import type { TableLook } from "$lib/cosmetics/cosmeticView.svelte";

	let {
		override,
		posterUrl,
		label
	}: {
		override: Partial<TableLook>;
		posterUrl: string | null;
		label: string;
	} = $props();

	const loading = loadStage();
</script>

{#await loading}
	<PreviewPoster {posterUrl} {label} {override} />
{:then { default: GamePreviewStage }}
	<GamePreviewStage {override} {posterUrl} {label} />
{:catch}
	<PreviewPoster {posterUrl} {label} {override} />
{/await}
