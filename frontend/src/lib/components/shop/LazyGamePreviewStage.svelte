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
	import type { TableLook } from "$lib/cosmetics/cosmeticView.svelte";
	import { assetUrl } from "$lib/utils/assetUrl";

	let {
		override,
		posterUrl,
		label
	}: {
		override: Partial<TableLook>;
		posterUrl: string | null;
		label: string;
	} = $props();

	const NEUTRAL_POSTER = "/assets/playmat.png";
	const loading = loadStage();
	const posterSrc = $derived(posterUrl ?? assetUrl(NEUTRAL_POSTER));
</script>

{#await loading}
	{@render poster()}
{:then { default: GamePreviewStage }}
	<GamePreviewStage {override} {posterUrl} {label} />
{:catch}
	{@render poster()}
{/await}

{#snippet poster()}
	<div class="stage-placeholder" role="img" aria-label={label}>
		<img src={posterSrc} alt="" draggable="false" />
	</div>
{/snippet}

<style>
	.stage-placeholder {
		width: 100%;
		aspect-ratio: 4 / 3;
		overflow: hidden;
	}

	.stage-placeholder img {
		display: block;
		width: 100%;
		height: 100%;
		object-fit: cover;
		image-rendering: pixelated;
		-webkit-user-select: none;
		user-select: none;
	}
</style>
