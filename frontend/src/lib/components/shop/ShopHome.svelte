<!-- The Shop home: the hero row, the type tiles, one shelf row per spec (the
     rules row draws rule-set cards), then the Palettes row when a palette is
     passed. Each row keeps its own tab stop on one card, and the arrow keys
     move it along the row. -->
<script lang="ts">
	import type { Snippet } from "svelte";
	import HeroRow from "$components/shop/HeroRow.svelte";
	import RuleSetCard from "$components/shop/RuleSetCard.svelte";
	import ShelfRow from "$components/shop/ShelfRow.svelte";
	import TypeTiles from "$components/shop/TypeTiles.svelte";
	import type { CatalogueItem, Loadout, Palette } from "$lib/avatar/types";
	import type { ShopType } from "$lib/shop/itemTypes";
	import { rovingFocus } from "$lib/shop/rovingFocus";
	import type { RuleSetItem } from "$lib/shop/rules";
	import { isRulesRow } from "$lib/shop/shopRows";
	import type { HeroEntry, HomeRowSpec, ShelfRowTitle } from "$lib/shop/shopRows";

	const PALETTE_ROW_ID = "palettes";
	const PALETTE_ROW_TITLE: ShelfRowTitle = {
		kind: "message",
		key: "shop_row_palettes",
		fallback: "Palettes"
	};

	let {
		rows,
		heroEntries,
		types,
		loadout,
		owned,
		cardFor,
		palettes = [],
		paletteCardFor,
		onhero,
		ontype,
		onseeall,
		onpalettes = () => {},
		onruleset
	}: {
		rows: HomeRowSpec[];
		heroEntries: HeroEntry[];
		types: ShopType[];
		/** The hero preview look: one shared look, or a stable per-item function. */
		loadout: Loadout | null | ((item: CatalogueItem) => Loadout | null);
		owned: Set<string>;
		/** Draws one card; the flag is true for the card that holds the row's tab stop. */
		cardFor: Snippet<[CatalogueItem, boolean]>;
		/** The palettes the Palettes row shelves; empty hides the row. */
		palettes?: Palette[];
		/** Draws one palette card; the flag is true for the row's tab stop. */
		paletteCardFor?: Snippet<[Palette, boolean]>;
		onhero: (entry: HeroEntry) => void;
		ontype: (type: ShopType) => void;
		onseeall: (row: HomeRowSpec) => void;
		/** The Palettes row's See all. */
		onpalettes?: () => void;
		/** A rule-set card in the rules row. */
		onruleset: (item: RuleSetItem) => void;
	} = $props();

	let activeByRow = $state<Record<string, number>>({});

	const paletteRow = $derived({ id: PALETTE_ROW_ID, title: PALETTE_ROW_TITLE, items: palettes });

	function tabStop(rowId: string, count: number): number {
		return Math.min(activeByRow[rowId] ?? 0, count - 1);
	}
</script>

<div class="shop-home">
	<HeroRow entries={heroEntries} {loadout} {owned} onselect={onhero} />

	<TypeTiles {types} onselect={ontype} />

	{#each rows as row (row.id)}
		<div
			class="shop-home-row"
			{@attach rovingFocus({
				selector: "[data-item-id]",
				onactive: (index) => (activeByRow[row.id] = index)
			})}
		>
			{#if isRulesRow(row)}
				{#snippet ruleCard(item: RuleSetItem)}
					<RuleSetCard
						{item}
						owned={owned.has(item.id)}
						selected={row.items.indexOf(item) === tabStop(row.id, row.items.length)}
						onselect={() => onruleset(item)}
					/>
				{/snippet}
				<ShelfRow spec={row} render={ruleCard} onseeall={() => onseeall(row)} />
			{:else}
				{#snippet rowCard(item: CatalogueItem)}
					{@render cardFor(item, row.items.indexOf(item) === tabStop(row.id, row.items.length))}
				{/snippet}
				<ShelfRow spec={row} render={rowCard} onseeall={() => onseeall(row)} />
			{/if}
		</div>
	{/each}

	{#if paletteCardFor && palettes.length > 0}
		{#snippet paletteCard(palette: Palette)}
			{@render paletteCardFor?.(
				palette,
				palettes.indexOf(palette) === tabStop(PALETTE_ROW_ID, palettes.length)
			)}
		{/snippet}
		<div
			class="shop-home-row"
			{@attach rovingFocus({
				selector: "[data-item-id]",
				onactive: (index) => (activeByRow[PALETTE_ROW_ID] = index)
			})}
		>
			<ShelfRow spec={paletteRow} render={paletteCard} onseeall={onpalettes} />
		</div>
	{/if}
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
