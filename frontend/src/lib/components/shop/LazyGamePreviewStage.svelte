<!-- Loads the game preview stage on first use, so the Shop and My Collection
     chunks do not carry the game board. Until the stage module is ready the slot shows the
     still poster; when the load fails twice it says so and offers a retry. -->
<script lang="ts" module>
	import { importWithRetry } from "$lib/shop/retryImport";

	type StageModule = typeof import("$components/shop/GamePreviewStage.svelte");

	let stageModule: Promise<StageModule> | null = null;

	function loadStage(): Promise<StageModule> {
		stageModule ??= importWithRetry(() => import("$components/shop/GamePreviewStage.svelte")).catch(
			(error: unknown) => {
				stageModule = null;
				throw error;
			}
		);
		return stageModule;
	}
</script>

<script lang="ts">
	import PreviewPoster from "$components/shop/PreviewPoster.svelte";
	import type { TableLook } from "$lib/cosmetics/cosmeticView.svelte";

	let {
		override,
		posterUrl,
		label,
		controls = true
	}: {
		override: Partial<TableLook>;
		posterUrl: string | null;
		label: string;
		/** The fullscreen control; off only inside a tile. */
		controls?: boolean;
	} = $props();

	let loading = $state.raw(loadStage());

	function retryLoad(): void {
		loading = loadStage();
	}
</script>

{#await loading}
	<PreviewPoster {posterUrl} {label} {override} {controls} />
{:then { default: GamePreviewStage }}
	<GamePreviewStage {override} {posterUrl} {label} {controls} />
{:catch}
	<PreviewPoster {posterUrl} {label} {override} {controls}>
		{#snippet notice()}
			<div class="load-failed" role="status">
				<span>Could not load the preview.</span>
				<button type="button" onclick={retryLoad}>Tap to retry</button>
			</div>
		{/snippet}
	</PreviewPoster>
{/await}

<style>
	.load-failed {
		position: absolute;
		inset-inline: 0;
		bottom: 0;
		z-index: 2;
		display: flex;
		align-items: center;
		justify-content: center;
		gap: 0.75rem;
		padding: 0.5rem;
		background: color-mix(in srgb, var(--bg) 82%, transparent);
		color: var(--text);
	}
</style>
