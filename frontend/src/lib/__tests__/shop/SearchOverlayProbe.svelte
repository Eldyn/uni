<!-- Test harness: renders ShopSearchOverlay with a probe card that shows the
     entry id and whether it holds the tab stop. -->
<script lang="ts">
	import ShopSearchOverlay from "$components/shop/ShopSearchOverlay.svelte";
	import type { ShopType } from "$lib/shop/itemTypes";
	import type { SearchEntry } from "$lib/shop/shopSearch";

	let {
		entries,
		types,
		popularOrder = [],
		nowMs = 0,
		locale = "en",
		onclose
	}: {
		entries: SearchEntry[];
		types: ShopType[];
		popularOrder?: string[];
		nowMs?: number;
		locale?: string;
		onclose: () => void;
	} = $props();
</script>

{#snippet probe(entry: SearchEntry, selected: boolean)}
	<button
		type="button"
		class="probe-card"
		data-item-id={entry.item.id}
		data-kind={entry.kind}
		tabindex={selected ? 0 : -1}>{entry.item.id}</button
	>
{/snippet}

<ShopSearchOverlay {entries} {types} {popularOrder} {nowMs} {locale} cardFor={probe} {onclose} />
