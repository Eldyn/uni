<!-- The 4:3 frame of a game preview: the still poster, or the live layer when
     one is given. The lazy loader and the game preview stage both draw this
     frame, so the stage keeps its size, border and background when the live
     stage takes over from the loader. -->
<script lang="ts">
	import type { Snippet } from "svelte";
	import type { HTMLAttributes } from "svelte/elements";
	import { assetUrl } from "$lib/utils/assetUrl";

	let {
		posterUrl,
		label,
		element = $bindable(null),
		class: className = "",
		live,
		...rest
	}: HTMLAttributes<HTMLDivElement> & {
		/** The still art; null shows the neutral table. */
		posterUrl: string | null;
		/** The accessible name of the stage. */
		label: string;
		element?: HTMLElement | null;
		class?: string;
		/** The live layer drawn in place of the poster. */
		live?: Snippet;
	} = $props();

	const NEUTRAL_POSTER = "/assets/playmat.png";
	const posterSrc = $derived(posterUrl ?? assetUrl(NEUTRAL_POSTER));
</script>

<div {...rest} class="preview-frame {className}" role="img" aria-label={label} bind:this={element}>
	{#if live}
		{@render live()}
	{:else}
		<img class="preview-poster" src={posterSrc} alt="" draggable="false" />
	{/if}
</div>

<style>
	.preview-frame {
		position: relative;
		width: 100%;
		aspect-ratio: 4 / 3;
		overflow: hidden;
		border: 2px solid var(--border);
		background: var(--table);
		contain: layout paint;
		container-type: inline-size;
	}

	.preview-poster {
		display: block;
		width: 100%;
		height: 100%;
		object-fit: cover;
		image-rendering: pixelated;
		-webkit-user-select: none;
		user-select: none;
	}
</style>
