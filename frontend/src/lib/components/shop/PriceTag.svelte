<!-- An item price: the Blank icon and the current price, with the struck list
     price and the percent-off flag while the item's sale window is open. -->
<script lang="ts">
	import { serverNow } from "$lib/content/serverClock";
	import BlankIcon from "$components/common/BlankIcon.svelte";
	import { shopItemText } from "$components/shop/ItemCard.svelte";
	import { activeSale } from "$lib/avatar/catalogue";
	import type { RuleSetItem } from "$lib/shop/rules";
	import type { CatalogueItem } from "$lib/avatar/types";
	import { storeI18n } from "$stores/i18n.svelte";

	let {
		item,
		nowMs = serverNow(),
		priceOverride = null
	}: {
		item: CatalogueItem | RuleSetItem;
		nowMs?: number;
		/** The price the server now charges, shown instead of the catalogue price. */
		priceOverride?: number | null;
	} = $props();

	const currencyName = $derived(shopItemText("shop_currency_name", "Blank", storeI18n.locale));
	const sale = $derived("mods" in item || priceOverride !== null ? null : activeSale(item, nowMs));
</script>

{#if sale}
	<s class="price-old">{item.price}</s>
	<span class="sale-flag pixel-bordered">-{sale.percentOff}%</span>
{/if}
<span class="price-current"
	><BlankIcon label={currencyName} />{priceOverride ?? sale?.price ?? item.price}</span
>

<style>
	.price-old {
		text-decoration: line-through;
		text-decoration-thickness: 2px;
	}

	.price-current {
		display: inline-flex;
		align-items: center;
		gap: 0.3rem;
	}

	.sale-flag {
		display: inline-flex;
		align-items: center;
		padding: calc(0.1rem + 2px) calc(0.3rem + 2px);
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 0.7rem;
		line-height: 1;
		letter-spacing: 0.04em;
		white-space: nowrap;
		--pc-border: var(--pixel-shadow);
		--pc-fill: var(--redCard);
		color: var(--on-card-fill);
	}
</style>
