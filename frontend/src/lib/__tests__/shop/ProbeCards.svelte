<!-- Test harness: renders FeedGrid or ShopHome with a probe card that shows
     its entry id and whether it holds the tab stop. -->
<script lang="ts">
	import FeedGrid from "$components/shop/FeedGrid.svelte";
	import ShopHome from "$components/shop/ShopHome.svelte";
	import type { CatalogueItem } from "$lib/avatar/types";
	import type { ShopType } from "$lib/shop/itemTypes";
	import type { ShelfRowSpec } from "$lib/shop/shopRows";

	let {
		view,
		title = "",
		items = [],
		empty = "",
		rows = [],
		heroItems = [],
		types = [],
		onhero = () => {},
		ontype = () => {},
		onseeall = () => {}
	}: {
		view: "grid" | "home";
		title?: string;
		items?: { id: string }[];
		empty?: string;
		rows?: ShelfRowSpec[];
		heroItems?: CatalogueItem[];
		types?: ShopType[];
		onhero?: (item: CatalogueItem) => void;
		ontype?: (type: ShopType) => void;
		onseeall?: (row: ShelfRowSpec) => void;
	} = $props();
</script>

{#snippet probe(entry: { id: string }, selected: boolean)}
	<button type="button" class="probe-card" data-item-id={entry.id} tabindex={selected ? 0 : -1}
		>{entry.id}</button
	>
{/snippet}

{#if view === "grid"}
	<FeedGrid {title} {items} card={probe} {empty} />
{:else}
	<ShopHome
		{rows}
		{heroItems}
		{types}
		loadout={null}
		owned={new Set()}
		cardFor={probe}
		{onhero}
		{ontype}
		{onseeall}
	/>
{/if}
