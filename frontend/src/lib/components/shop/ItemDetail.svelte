<!-- The shared purchase summary: the art on its rarity frame, the name, rarity
     and price, and a rule set's mods. It carries no actions; the purchase modal
     owns CONFIRM, CANCEL and the cosmetic equip controls. -->
<script lang="ts">
	import { serverNow } from "$lib/content/serverClock";
	import AvatarFit from "$components/common/AvatarFit.svelte";
	import PriceTag from "$components/shop/PriceTag.svelte";
	import RarityFrame from "$components/shop/RarityFrame.svelte";
	import { itemLabelKey, shopItemText } from "$components/shop/ItemCard.svelte";
	import { itemPreviewLoadout } from "$lib/avatar/previewLoadout";
	import { storeI18n } from "$stores/i18n.svelte";
	import { RARITY_COLOURS, rarityLabelColour, rarityLabelKey } from "$lib/shop/rarity";
	import { BUY_FAILURE_TEXT } from "$lib/shop/buyFailure";
	import type { BuyFailure } from "$lib/shop/shopBackend";
	import type { RuleSetItem } from "$lib/shop/rules";
	import type { CatalogueItem, Loadout } from "$lib/avatar/types";

	type ShopEntry = CatalogueItem | RuleSetItem;

	function isRuleSetItem(entry: ShopEntry): entry is RuleSetItem {
		return "mods" in entry;
	}

	let {
		item,
		owned,
		loadout,
		error = null,
		nowMs = serverNow(),
		priceOverride = null
	}: {
		item: ShopEntry;
		owned: boolean;
		/** The frozen storefront base: its display body and saved decoration dress the preview. */
		loadout: Loadout;
		error?: BuyFailure | null;
		nowMs?: number;
		priceOverride?: number | null;
	} = $props();

	const locale = $derived(storeI18n.locale);
	const ruleSet = $derived(isRuleSetItem(item) ? item : null);
	const name = $derived(
		isRuleSetItem(item)
			? shopItemText(itemLabelKey(item.id), item.name, locale)
			: shopItemText(itemLabelKey(item.id), item.id, locale)
	);
	const rarityName = $derived(shopItemText(rarityLabelKey(item.rarity), item.rarity, locale));
	const preview = $derived(isRuleSetItem(item) ? null : itemPreviewLoadout(item, loadout, owned));

	/** The localized name of one of the mods a rule set grants. */
	function modName(id: string): string {
		return shopItemText(`rule_label_${id}`, id, locale);
	}

	const failure = $derived(
		error ? shopItemText(BUY_FAILURE_TEXT[error][0], BUY_FAILURE_TEXT[error][1], locale) : null
	);
</script>

<div class="item-detail" style="--rarity-colour: {RARITY_COLOURS[item.rarity]}">
	{#if !ruleSet && preview}
		<div class="detail-art">
			<RarityFrame rarity={item.rarity}>
				<span class="item-art" aria-hidden="true"><AvatarFit loadout={preview} /></span>
			</RarityFrame>
		</div>
	{/if}

	<h2 class="detail-name font-heading">{name}</h2>
	<p class="detail-rarity font-tiny" style="color: {rarityLabelColour(item.rarity)}">
		{rarityName}
	</p>
	<p class="detail-price font-pixel">
		<PriceTag {item} {nowMs} {priceOverride} />
	</p>

	{#if ruleSet}
		<ul class="detail-mods font-tiny">
			{#each ruleSet.mods as mod (mod)}
				<li>{modName(mod)}</li>
			{/each}
		</ul>
	{/if}

	{#if failure}
		<p class="detail-error font-tiny" role="alert">{failure}</p>
	{/if}
</div>

<style>
	.item-detail {
		display: flex;
		flex-direction: column;
		align-items: center;
		gap: 0.4rem;
		width: 100%;
		min-width: 0;
	}

	.detail-art {
		display: flex;
		width: 160px;
		height: 160px;
	}

	.detail-art :global(.rarity-frame) {
		flex: 1;
		align-items: center;
		justify-content: center;
	}

	.item-art {
		display: block;
		width: 100%;
		height: 100%;
	}

	.detail-name {
		margin: 0;
		min-width: 0;
		overflow-wrap: anywhere;
		text-align: center;
		font-size: 1rem;
		color: var(--text-h);
	}

	.detail-rarity {
		margin: 0;
		text-transform: uppercase;
		letter-spacing: 0.08em;
	}

	.detail-price {
		display: flex;
		align-items: center;
		gap: 0.3rem;
		margin: 0;
		color: var(--accent);
	}

	.detail-error {
		margin: 0;
		color: var(--danger, #ff6b6b);
		text-align: center;
	}

	.detail-mods {
		display: flex;
		flex-direction: column;
		gap: 0.15rem;
		margin: 0;
		padding: 0;
		list-style: none;
		text-align: center;
		color: var(--text);
	}
</style>
