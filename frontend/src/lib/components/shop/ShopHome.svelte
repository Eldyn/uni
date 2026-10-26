<!-- The Shop home: the hero row, the type tiles, then one shelf row per spec.
     Each row keeps its own tab stop on one card, and the arrow keys move it
     along the row. -->
<script lang="ts">
	import type { Snippet } from "svelte";
	import HeroRow from "$components/shop/HeroRow.svelte";
	import ShelfRow from "$components/shop/ShelfRow.svelte";
	import TypeTiles from "$components/shop/TypeTiles.svelte";
	import type { CatalogueItem, Loadout } from "$lib/avatar/types";
	import type { ShopType } from "$lib/shop/itemTypes";
	import { rovingFocus } from "$lib/shop/rovingFocus";
	import type { ShelfRowSpec } from "$lib/shop/shopRows";

	let {
		rows,
		heroItems,
		types,
		loadout,
		owned,
		cardFor,
		onhero,
		ontype,
		onseeall
	}: {
		rows: ShelfRowSpec[];
		heroItems: CatalogueItem[];
		types: ShopType[];
		/** The hero preview look: one shared look, or a stable per-item function. */
		loadout: Loadout | null | ((item: CatalogueItem) => Loadout | null);
		owned: Set<string>;
		/** Draws one card; the flag is true for the card that holds the row's tab stop. */
		cardFor: Snippet<[CatalogueItem, boolean]>;
		onhero: (item: CatalogueItem) => void;
		ontype: (type: ShopType) => void;
		onseeall: (row: ShelfRowSpec) => void;
	} = $props();

	let activeByRow = $state<Record<string, number>>({});

	function tabStop(row: ShelfRowSpec): number {
		return Math.min(activeByRow[row.id] ?? 0, row.items.length - 1);
	}
</script>

<div class="shop-home">
	<HeroRow items={heroItems} {loadout} {owned} onselect={onhero} />

	<TypeTiles {types} onselect={ontype} />

	{#each rows as row (row.id)}
		{#snippet rowCard(item: CatalogueItem)}
			{@render cardFor(item, row.items.indexOf(item) === tabStop(row))}
		{/snippet}
		<div
			class="shop-home-row"
			{@attach rovingFocus({
				selector: "[data-item-id]",
				onactive: (index) => (activeByRow[row.id] = index)
			})}
		>
			<ShelfRow spec={row} render={rowCard} onseeall={() => onseeall(row)} />
		</div>
	{/each}
</div>

<style>
	.shop-home {
		display: flex;
		flex-direction: column;
		gap: 1.25rem;
		min-width: 0;
	}

	.shop-home-row {
		min-width: 0;
	}
</style>
