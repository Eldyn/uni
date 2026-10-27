<!-- The purchase confirmation popup: the shared item summary, the current
     balance and the balance after the purchase, then CONFIRM and CANCEL. A
     guest gets Register instead of CONFIRM. The modal stays open with the
     backend's reason line when a buy fails. -->
<script lang="ts">
	import BlankIcon from "$components/common/BlankIcon.svelte";
	import Modal from "$components/common/Modal.svelte";
	import ItemDetail from "$components/shop/ItemDetail.svelte";
	import { itemLabelKey, shopItemText } from "$components/shop/ItemCard.svelte";
	import { storeCosmetics } from "$stores/cosmetics.svelte";
	import { storeI18n } from "$stores/i18n.svelte";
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
		error = null,
		pending = false,
		onconfirm,
		oncancel,
		onregister
	}: {
		item: ShopEntry;
		owned: boolean;
		balance: number;
		guest: boolean;
		/** The frozen storefront base: its display body and saved decoration dress the preview. */
		loadout: Loadout;
		error?: BuyFailure | null;
		pending?: boolean;
		onconfirm: () => void;
		oncancel: () => void;
		onregister: () => void;
	} = $props();

	const locale = $derived(storeI18n.locale);
	const currencyName = $derived(shopItemText("shop_currency_name", "Blank", locale));
	const name = $derived(
		isRuleSetItem(item)
			? shopItemText(itemLabelKey(item.id), item.name, locale)
			: shopItemText(itemLabelKey(item.id), item.id, locale)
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

	/** The cosmetic slot this item equips into, or null for an avatar item. */
	const cosmeticSlot = $derived(
		!isRuleSetItem(item) && COSMETIC_SLOTS.has(item.slot) ? (item.slot as CosmeticSlot) : null
	);
	const showUse = $derived(cosmeticSlot !== null && owned);
	const equipped = $derived(
		cosmeticSlot !== null && storeCosmetics.slots[cosmeticSlot] === item.id
	);

	const balanceAfter = $derived(Math.max(0, balance - item.price));
	const tooPoor = $derived(!guest && !owned && balance < item.price);
	const buyDisabled = $derived(owned || tooPoor || pending);
	const reason = $derived(
		owned && !showUse
			? shopItemText("shop_error_already_owned", "You already own this.", locale)
			: tooPoor
				? shopItemText("shop_insufficient_cash", "Not enough Blank", locale)
				: null
	);

	function confirm(): void {
		if (guest) {
			onregister();
			return;
		}
		if (!buyDisabled) onconfirm();
	}
</script>

<Modal open={true} ariaLabel={name} onclose={oncancel}>
	<div class="purchase-modal">
		<ItemDetail {item} {owned} {loadout} {error} />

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
