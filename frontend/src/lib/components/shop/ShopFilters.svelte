<!-- The shelf toolbar: rarity, name search and sort. The screen owns the values
     and applies them to the grid; this component only reports changes. -->
<script module lang="ts">
	import type { Rarity } from "$lib/avatar/types";
	import type { ShopSort } from "$lib/shop/shopSearch";
	import { shopItemText } from "$components/shop/ItemCard.svelte";

	export type { ShopSort } from "$lib/shop/shopSearch";

	export type ShopRarityFilter = Rarity | "all";

	export type ShopSortOption = { value: ShopSort; label: string };

	/** The sort choices, shared by the grid toolbar and the search overlay. */
	export function shopSortOptions(locale: string): ShopSortOption[] {
		return [
			{ value: "popular", label: shopItemText("shop_sort_popular", "Popular", locale) },
			{ value: "newest", label: shopItemText("shop_sort_newest", "Newest", locale) },
			{
				value: "priceAsc",
				label: shopItemText("shop_sort_price_asc", "Price: low to high", locale)
			},
			{
				value: "priceDesc",
				label: shopItemText("shop_sort_price_desc", "Price: high to low", locale)
			}
		];
	}
</script>

<script lang="ts">
	import { RARITIES } from "$lib/avatar/types";
	import { rarityLabelKey } from "$lib/shop/rarity";
	import { storeI18n } from "$stores/i18n.svelte";

	let {
		rarity = $bindable("all"),
		query = $bindable(""),
		sort = $bindable("popular"),
		showSort = true
	}: {
		rarity?: ShopRarityFilter;
		query?: string;
		sort?: ShopSort;
		/** False when the list already has its own order, such as a shop feed. */
		showSort?: boolean;
	} = $props();

	const locale = $derived(storeI18n.locale);
	const rarityLabel = $derived(shopItemText("shop_filter_rarity", "Rarity", locale));
	const nameLabel = $derived(shopItemText("shop_filter_name", "Name", locale));
	const sortLabel = $derived(shopItemText("shop_filter_sort", "Sort", locale));
	const allLabel = $derived(shopItemText("shop_tab_all", "All", locale));

	const rarityOptions = $derived(
		RARITIES.map((value) => ({
			value,
			label: shopItemText(rarityLabelKey(value), value, locale)
		}))
	);

	const sortOptions = $derived(shopSortOptions(locale));
</script>

<div class="shop-filters">
	<div class="shop-filters-grid" data-sort={showSort ? "true" : "false"}>
		<label class="shop-filter" data-filter-area="rarity">
			<span class="shop-filter-label font-tiny">{rarityLabel}</span>
			<select class="shop-filter-control font-tiny" data-filter="rarity" bind:value={rarity}>
				<option value="all">{allLabel}</option>
				{#each rarityOptions as option (option.value)}
					<option value={option.value}>{option.label}</option>
				{/each}
			</select>
		</label>

		<label class="shop-filter" data-filter-area="name">
			<span class="shop-filter-label font-tiny">{nameLabel}</span>
			<input
				class="shop-filter-control font-tiny"
				data-filter="name"
				type="search"
				bind:value={query}
			/>
		</label>

		{#if showSort}
			<label class="shop-filter" data-filter-area="sort">
				<span class="shop-filter-label font-tiny">{sortLabel}</span>
				<select class="shop-filter-control font-tiny" data-filter="sort" bind:value={sort}>
					{#each sortOptions as option (option.value)}
						<option value={option.value}>{option.label}</option>
					{/each}
				</select>
			</label>
		{/if}
	</div>
</div>

<style>
	/* INFO: the toolbar sits in panes of many widths, so it sizes off its own
	   width: Name takes a full row when narrow, all three share one when wide. */
	.shop-filters {
		position: relative;
		z-index: 1;
		container-type: inline-size;
	}

	.shop-filters-grid {
		display: grid;
		grid-template-columns: repeat(2, minmax(0, 1fr));
		grid-template-areas:
			"name name"
			"rarity sort";
		align-items: end;
		gap: 0.5rem 0.75rem;
	}

	.shop-filters-grid[data-sort="false"] {
		grid-template-areas: "rarity name";
	}

	@container (min-width: 26rem) {
		.shop-filters-grid {
			grid-template-columns: minmax(0, 1fr) minmax(0, 1.5fr) minmax(0, 1fr);
			grid-template-areas: "rarity name sort";
		}

		.shop-filters-grid[data-sort="false"] {
			grid-template-columns: minmax(0, 1fr) minmax(0, 2.5fr);
			grid-template-areas: "rarity name";
		}
	}

	.shop-filter {
		display: flex;
		flex-direction: column;
		gap: 0.2rem;
		min-width: 0;
	}

	.shop-filter[data-filter-area="rarity"] {
		grid-area: rarity;
	}

	.shop-filter[data-filter-area="name"] {
		grid-area: name;
	}

	.shop-filter[data-filter-area="sort"] {
		grid-area: sort;
	}

	.shop-filter-label {
		color: var(--backdrop-text);
		letter-spacing: 0.06em;
		text-transform: uppercase;
	}

	.shop-filter-control {
		width: 100%;
		min-width: 0;
		padding: 0.35rem 0.45rem;
		border: 1px solid var(--surface-deep);
		border-radius: 0;
		background: var(--surface);
		color: var(--text-h);
	}
</style>
