<!-- The equipped `background` cosmetic, drawn behind the transparent 3D table
     canvas. With no background the layer is absent and the flat table colour
     of the screen shows through. -->
<script lang="ts">
	import { backdropUrl } from "$lib/cosmetics/backdropUrl";
	import { useCosmeticView } from "$lib/cosmetics/cosmeticView.svelte";

	const cosmeticView = useCosmeticView();
	const url = $derived(backdropUrl(cosmeticView.look.background));
</script>

{#if url}
	<div
		class="table-backdrop"
		data-testid="table-backdrop"
		aria-hidden="true"
		style:background-image={`url("${url}")`}
	></div>
{/if}

<style>
	.table-backdrop {
		position: absolute;
		inset: 0;
		pointer-events: none;
		background-position: center;
		background-repeat: no-repeat;
		background-size: cover;
		image-rendering: pixelated;
	}
</style>
