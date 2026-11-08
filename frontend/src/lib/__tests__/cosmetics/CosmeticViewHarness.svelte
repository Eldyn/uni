<script lang="ts">
	import { provideCosmeticView, type CosmeticView } from "$lib/cosmetics/cosmeticView.svelte";
	import CosmeticViewReader from "./CosmeticViewReader.svelte";

	let { view }: { view?: CosmeticView } = $props();

	// svelte-ignore state_referenced_locally
	if (view) provideCosmeticView(view);
</script>

<CosmeticViewReader />
