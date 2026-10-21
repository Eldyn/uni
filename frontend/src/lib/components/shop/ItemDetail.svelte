<!-- The item detail panel: the art on its rarity frame, the name, rarity and
     price, and the BUY / TRY ON actions. An owned cosmetic offers Use instead,
     turning into a disabled Equipped state once it is active. BUY is disabled
     with a reason line when the item is owned or the balance falls short, and a
     guest sees "Register to buy" instead. A rule set has no art and no preview:
     it lists the mods it grants and offers BUY only. Escape closes the panel. -->
<script lang="ts">
	import { onMount } from "svelte";
	import AvatarFit from "$components/common/AvatarFit.svelte";
	import BlankIcon from "$components/common/BlankIcon.svelte";
	import RarityFrame from "$components/shop/RarityFrame.svelte";
	import { itemLabelKey, shopItemText } from "$components/shop/ItemCard.svelte";
	import { itemPreviewLoadout } from "$lib/avatar/previewLoadout";
	import { storeCosmetics } from "$stores/cosmetics.svelte";
	import { storeI18n } from "$stores/i18n.svelte";
	import { RARITY_COLOURS, rarityLabelColour, rarityLabelKey } from "$lib/shop/rarity";
	import { BUY_FAILURE_TEXT } from "$lib/shop/buyFailure";
	import type { BuyFailure } from "$lib/shop/shopBackend";
	import type { RuleSetItem } from "$lib/shop/rules";
	import type { CatalogueItem, CosmeticSlot, Loadout } from "$lib/avatar/types";

	const COSMETIC_SLOTS: ReadonlySet<string> = new Set(["card_face", "card_back", "playmat"]);

	type ShopEntry = CatalogueItem | RuleSetItem;

	function isRuleSetItem(entry: ShopEntry): entry is RuleSetItem {
		return "mods" in entry;
	}

	let {
		item,
		owned,
		balance,
		guest,
		loadout,
		onbuy,
		ontry,
		onclose,
		error = null
	}: {
		item: ShopEntry;
		owned: boolean;
		balance: number;
		guest: boolean;
		/** The viewer's saved look: its shape and skin dress the preview. */
		loadout: Loadout;
		onbuy: () => void;
		ontry: () => void;
		onclose: () => void;
		error?: BuyFailure | null;
	} = $props();

	const locale = $derived(storeI18n.locale);
	const currencyName = $derived(shopItemText("shop_currency_name", "Blank", locale));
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

	const buyLabel = $derived(
		guest
			? shopItemText("shop_register_to_buy", "Register to buy", locale)
			: shopItemText("shop_buy", "BUY", locale)
	);
	const tryLabel = $derived(shopItemText("shop_try_on", "TRY ON", locale));
	const useLabel = $derived(shopItemText("shop_use", "Use", locale));
	const equippedLabel = $derived(shopItemText("shop_equipped", "Equipped", locale));
	const closeLabel = $derived(shopItemText("shop_close", "Close", locale));

	/** The cosmetic slot this item equips into, or null for an avatar item. */
	const cosmeticSlot = $derived(
		!isRuleSetItem(item) && COSMETIC_SLOTS.has(item.slot) ? (item.slot as CosmeticSlot) : null
	);
	const showUse = $derived(cosmeticSlot !== null && owned);
	const equipped = $derived(
		cosmeticSlot !== null && storeCosmetics.slots[cosmeticSlot] === item.id
	);

	const tooPoor = $derived(!guest && !owned && balance < item.price);
	const buyDisabled = $derived(guest || owned || tooPoor);
	const reason = $derived(
		owned && !showUse
			? shopItemText("shop_error_already_owned", "You already own this.", locale)
			: tooPoor
				? shopItemText("shop_insufficient_cash", "Not enough Blank", locale)
				: null
	);
	const failure = $derived(
		error ? shopItemText(BUY_FAILURE_TEXT[error][0], BUY_FAILURE_TEXT[error][1], locale) : null
	);

	onMount(() => {
		function handleKeydown(event: KeyboardEvent): void {
			if (event.key === "Escape") onclose();
		}
		window.addEventListener("keydown", handleKeydown);
		return () => window.removeEventListener("keydown", handleKeydown);
	});
</script>

<div
	class="item-detail"
	role="dialog"
	aria-label={name}
	tabindex="-1"
	style="--rarity-colour: {RARITY_COLOURS[item.rarity]}"
>
	<button type="button" class="detail-close font-tiny" aria-label={closeLabel} onclick={onclose}>
		<span aria-hidden="true">×</span>
	</button>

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
		<BlankIcon label={currencyName} />{item.price}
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

	<div class="detail-actions">
		{#if showUse}
			<button
				type="button"
				class="btn detail-use"
				data-cosmetic-use={equipped ? undefined : "true"}
				data-cosmetic-equipped={equipped ? "true" : undefined}
				disabled={equipped}
				onclick={() => {
					if (!equipped && cosmeticSlot) void storeCosmetics.equip(cosmeticSlot, item.id);
				}}
			>
				{equipped ? equippedLabel : useLabel}
			</button>
		{:else}
			<button
				type="button"
				class="btn detail-buy"
				disabled={buyDisabled}
				onclick={() => {
					if (!buyDisabled) onbuy();
				}}
			>
				{buyLabel}
			</button>
			{#if !ruleSet}
				<button type="button" class="btn-secondary detail-try" onclick={ontry}>{tryLabel}</button>
			{/if}
		{/if}
	</div>

	{#if reason}
		<p class="detail-reason font-tiny">{reason}</p>
	{/if}
</div>

<style>
	.item-detail {
		position: fixed;
		top: 0;
		right: 0;
		bottom: 0;
		z-index: 40;
		display: flex;
		flex-direction: column;
		align-items: center;
		gap: 0.4rem;
		width: min(360px, 92vw);
		min-width: 0;
		padding: 1.5rem 1rem;
		overflow-y: auto;
		border-left: 2px solid var(--rarity-colour);
		background: var(--surface);
		/* A rarity-coloured glow marks the drawer's edge over the grid. */
		box-shadow: -8px 0 24px color-mix(in srgb, var(--rarity-colour) 45%, transparent);
	}

	.detail-close {
		position: absolute;
		top: 0.25rem;
		right: 0.25rem;
		padding: 0.1rem 0.4rem;
		border: none;
		background: none;
		color: var(--text);
		cursor: pointer;
	}

	.detail-art {
		display: flex;
		width: 208px;
		height: 208px;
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

	.detail-actions {
		display: flex;
		gap: 0.5rem;
		margin-top: 0.25rem;
	}

	.detail-actions button:disabled {
		opacity: 0.5;
		cursor: not-allowed;
	}

	.detail-reason {
		margin: 0;
		color: var(--text);
		text-align: center;
	}
</style>
