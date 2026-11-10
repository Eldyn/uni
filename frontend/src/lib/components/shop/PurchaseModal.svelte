<!-- The purchase confirmation popup: the shared item summary (or, for a
     palette, its swatch strip, name, rarity and price), the current balance
     and the balance after the purchase, then CONFIRM and CANCEL. A guest gets
     Register instead of CONFIRM. The modal stays open with the backend's
     reason line when a buy fails. -->
<script lang="ts">
	import { serverNow } from "$lib/content/serverClock";
	import BlankIcon from "$components/common/BlankIcon.svelte";
	import Modal from "$components/common/Modal.svelte";
	import ItemDetail from "$components/shop/ItemDetail.svelte";
	import PalettePreview from "$components/shop/PalettePreview.svelte";
	import { itemLabelKey, shopItemText } from "$components/shop/ItemCard.svelte";
	import { effectivePrice } from "$lib/avatar/catalogue";
	import { palettePrice } from "$lib/avatar/palettes";
	import { BUY_FAILURE_TEXT } from "$lib/shop/buyFailure";
	import { paletteRarity, rarityLabelColour, rarityLabelKey } from "$lib/shop/rarity";
	import { storeCosmetics } from "$stores/cosmetics.svelte";
	import { storeI18n } from "$stores/i18n.svelte";
	import type { BuyFailure } from "$lib/shop/shopBackend";
	import type { RuleSetItem } from "$lib/shop/rules";
	import { isCosmeticSlot, isFxSlot } from "$lib/avatar/types";
	import type { CatalogueItem, CosmeticSlot, Loadout, Palette } from "$lib/avatar/types";

	type ShopEntry = CatalogueItem | RuleSetItem;

	const NO_OWNED_IDS: ReadonlySet<string> = new Set();
	const SUMMARY_CELL_SIZE = 16;

	function isRuleSetItem(entry: ShopEntry | Palette): entry is RuleSetItem {
		return "mods" in entry;
	}

	function isPalette(entry: ShopEntry | Palette): entry is Palette {
		return "swatches" in entry;
	}

	let {
		item,
		owned,
		balance,
		guest,
		loadout,
		error = null,
		pending = false,
		nowMs = serverNow(),
		priceOverride = null,
		onconfirm,
		oncancel,
		onregister
	}: {
		item: ShopEntry | Palette;
		owned: boolean;
		balance: number;
		guest: boolean;
		/** The frozen storefront base: its display body and saved decoration dress the preview. */
		loadout: Loadout;
		error?: BuyFailure | null;
		pending?: boolean;
		nowMs?: number;
		/** The price the server now charges after a `price_changed` refusal. */
		priceOverride?: number | null;
		/** Called with the price on screen, which the server checks. */
		onconfirm: (shownPrice: number) => void;
		oncancel: () => void;
		onregister: () => void;
	} = $props();

	const locale = $derived(storeI18n.locale);
	const currencyName = $derived(shopItemText("shop_currency_name", "Blank", locale));
	const palette = $derived(isPalette(item) ? item : null);
	const shopEntry = $derived(isPalette(item) ? null : item);
	const name = $derived(
		isPalette(item)
			? shopItemText(`shop_palette_${item.id.replaceAll(":", "_")}`, item.name, locale)
			: isRuleSetItem(item)
				? shopItemText(itemLabelKey(item.id), item.name, locale)
				: shopItemText(itemLabelKey(item.id), item.id, locale)
	);
	const price = $derived(
		priceOverride !== null
			? priceOverride
			: isPalette(item)
				? (palettePrice(item) ?? 0)
				: isRuleSetItem(item)
					? item.price
					: effectivePrice(item, nowMs)
	);
	const paletteRarityName = $derived(
		palette
			? shopItemText(rarityLabelKey(paletteRarity(palette)), paletteRarity(palette), locale)
			: ""
	);
	const paletteKicker = $derived(shopItemText("shop_palette_buy", "Buy palette", locale));
	const failure = $derived(
		error ? shopItemText(BUY_FAILURE_TEXT[error][0], BUY_FAILURE_TEXT[error][1], locale) : null
	);
	const balanceLabel = $derived(shopItemText("shop_balance", "Balance", locale));
	const balanceAfterLabel = $derived(shopItemText("shop_balance_after", "After purchase", locale));
	const confirmLabel = $derived(
		guest
			? shopItemText("shop_register", "Register", locale)
			: shopItemText("shop_confirm", "CONFIRM", locale)
	);
	const cancelLabel = $derived(shopItemText("shop_cancel", "CANCEL", locale));
	const useLabel = $derived(shopItemText("shop_use", "Use", locale));
	const equippedLabel = $derived(shopItemText("shop_equipped", "Equipped", locale));

	/** The table slot this item equips into; null for an avatar item and
	 *  for a catalogue-only fx item, which is never equipped. */
	const cosmeticSlot = $derived(
		!isPalette(item) && !isRuleSetItem(item) && isCosmeticSlot(item.slot)
			? (item.slot as CosmeticSlot)
			: null
	);
	const showUse = $derived(cosmeticSlot !== null && owned);
	const equipped = $derived(
		cosmeticSlot !== null && storeCosmetics.slots[cosmeticSlot] === item.id
	);

	/** An fx item is in the catalogue, but the server never sells it in v1. */
	const notForSale = $derived(!isPalette(item) && !isRuleSetItem(item) && isFxSlot(item.slot));

	const balanceAfter = $derived(Math.max(0, balance - price));
	const tooPoor = $derived(!guest && !owned && balance < price);
	const buyDisabled = $derived(owned || tooPoor || pending || notForSale);
	const reason = $derived(
		owned && !showUse
			? shopItemText("shop_error_already_owned", "You already own this.", locale)
			: notForSale
				? shopItemText("shop_error_not_available", "This item is no longer available.", locale)
				: tooPoor
					? shopItemText("shop_insufficient_cash", "Not enough Blank", locale)
					: null
	);

	function confirm(): void {
		if (guest) {
			onregister();
			return;
		}
		if (!buyDisabled) onconfirm(price);
	}
</script>

<Modal open={true} ariaLabel={name} onclose={oncancel}>
	<div class="purchase-modal">
		{#if palette}
			<div class="palette-summary">
				<div class="palette-summary-strip">
					<PalettePreview
						{palette}
						mode="strip"
						viewer={loadout}
						owned={NO_OWNED_IDS}
						cellSize={SUMMARY_CELL_SIZE}
					/>
				</div>
				<p class="palette-summary-kicker font-tiny">{paletteKicker}</p>
				<h2 class="palette-summary-name font-heading">{name}</h2>
				<p
					class="palette-summary-rarity font-tiny"
					style="color: {rarityLabelColour(paletteRarity(palette))}"
				>
					{paletteRarityName}
				</p>
				<p class="palette-summary-price font-pixel" data-purchase-price>
					<BlankIcon label={currencyName} />{price}
				</p>
				{#if failure}
					<p class="palette-summary-error font-tiny" role="alert">{failure}</p>
				{/if}
			</div>
		{:else if shopEntry}
			<ItemDetail item={shopEntry} {owned} {loadout} {error} {nowMs} {priceOverride} />
		{/if}

		{#if !showUse}
			<div class="purchase-balance">
				<span class="purchase-balance-label font-tiny">{balanceLabel}</span>
				<span class="purchase-balance-value" data-purchase-balance>
					<BlankIcon label={currencyName} />{balance}
				</span>
			</div>
			<div class="purchase-balance">
				<span class="purchase-balance-label font-tiny">{balanceAfterLabel}</span>
				<span class="purchase-balance-value" data-purchase-balance-after>
					<BlankIcon label={currencyName} />{balanceAfter}
				</span>
			</div>
		{/if}

		<div class="purchase-actions">
			{#if showUse}
				<button
					type="button"
					class="btn"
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
					class="btn purchase-confirm"
					data-purchase-confirm
					disabled={guest ? pending : buyDisabled}
					onclick={confirm}
				>
					{confirmLabel}
				</button>
			{/if}
			<button
				type="button"
				class="btn-secondary purchase-cancel"
				data-purchase-cancel
				onclick={oncancel}
			>
				{cancelLabel}
			</button>
		</div>

		{#if reason}
			<p class="purchase-reason font-tiny">{reason}</p>
		{/if}
	</div>
</Modal>

<style>
	.purchase-modal {
		display: flex;
		flex-direction: column;
		align-items: center;
		gap: 0.65rem;
		width: min(22rem, 78vw);
	}

	.palette-summary {
		display: flex;
		flex-direction: column;
		align-items: center;
		gap: 0.4rem;
		width: 100%;
		min-width: 0;
	}

	.palette-summary-strip {
		display: flex;
		justify-content: center;
		width: 100%;
		padding: 0.5rem;
		border: 2px solid var(--border);
		background: var(--surface-deep);
		box-sizing: border-box;
	}

	.palette-summary-strip :global(.palette-strip) {
		justify-content: center;
	}

	.palette-summary-kicker,
	.palette-summary-rarity {
		margin: 0;
		text-transform: uppercase;
		letter-spacing: 0.08em;
	}

	.palette-summary-kicker {
		color: var(--text);
	}

	.palette-summary-name {
		margin: 0;
		min-width: 0;
		overflow-wrap: anywhere;
		text-align: center;
		font-size: 1rem;
		color: var(--text-h);
	}

	.palette-summary-price {
		display: flex;
		align-items: center;
		gap: 0.3rem;
		margin: 0;
		color: var(--accent);
	}

	.palette-summary-error {
		margin: 0;
		color: var(--danger, #ff6b6b);
		text-align: center;
	}

	.purchase-balance {
		display: flex;
		align-items: center;
		justify-content: space-between;
		gap: 1rem;
		width: 100%;
		padding: 0.25rem 0.5rem;
		border-top: 1px solid var(--border);
	}

	.purchase-balance-label {
		color: var(--text);
	}

	.purchase-balance-value {
		display: flex;
		align-items: center;
		gap: 0.3rem;
		font-family: var(--pypx);
		font-weight: 800;
		color: var(--accent);
	}

	.purchase-actions {
		display: flex;
		gap: 0.5rem;
		width: 100%;
	}

	.purchase-actions button {
		flex: 1;
	}

	.purchase-actions button:disabled {
		opacity: 0.5;
		cursor: not-allowed;
	}

	.purchase-reason {
		margin: 0;
		color: var(--text);
		text-align: center;
	}
</style>
