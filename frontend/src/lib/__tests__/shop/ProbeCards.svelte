<!-- Test harness: renders FeedGrid or ShopHome with a probe card that shows
     its entry id and whether it holds the tab stop. -->
<script lang="ts">
	import FeedGrid from "$components/shop/FeedGrid.svelte";
	import ShopHome from "$components/shop/ShopHome.svelte";
	import type { Palette } from "$lib/avatar/types";
	import type { ShopType } from "$lib/shop/itemTypes";
	import type { RuleSetItem } from "$lib/shop/rules";
	import type { HeroEntry, HomeRowSpec } from "$lib/shop/shopRows";

	let {
		view,
		title = "",
		items = [],
		empty = "",
		rows = [],
		heroEntries = [],
		types = [],
		palettes = [],
		onhero = () => {},
		ontype = () => {},
		onseeall = () => {},
		onpalettes = () => {},
		onruleset = () => {}
	}: {
		view: "grid" | "home";
		title?: string;
		items?: { id: string }[];
		empty?: string;
		rows?: HomeRowSpec[];
		heroEntries?: HeroEntry[];
		types?: ShopType[];
		palettes?: Palette[];
		onhero?: (entry: HeroEntry) => void;
		ontype?: (type: ShopType) => void;
		onseeall?: (row: HomeRowSpec) => void;
		onpalettes?: () => void;
		onruleset?: (item: RuleSetItem) => void;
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
		{heroEntries}
		{types}
		{palettes}
		loadout={null}
		owned={new Set()}
		cardFor={probe}
		paletteCardFor={probe}
		{onhero}
		{ontype}
		{onseeall}
		{onpalettes}
		{onruleset}
	/>
{/if}
