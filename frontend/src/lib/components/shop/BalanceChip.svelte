<!-- The account's Blank balance: the currency icon and the amount in a bordered
     chip, with a [+] that asks for the Get Blanks sheet. Lives in the top bar,
     so every screen shows the same wallet. -->
<script lang="ts">
	import BlankIcon from "$components/common/BlankIcon.svelte";
	import { shopItemText } from "$components/shop/ItemCard.svelte";
	import { storeI18n } from "$stores/i18n.svelte";

	let { balance, onadd }: { balance: number; onadd?: () => void } = $props();

	const locale = $derived(storeI18n.locale);
	const currencyName = $derived(shopItemText("shop_currency_name", "Blank", locale));
	const addLabel = $derived(shopItemText("shop_blanks_add", "Get Blanks", locale));
</script>

<div class="shop-balance font-pixel">
	<span class="shop-balance-amount" data-balance={balance}>
		<BlankIcon label={currencyName} />{balance}
	</span>
	{#if onadd}
		<button
			type="button"
			class="shop-balance-add"
			aria-label={addLabel}
			title={addLabel}
			onclick={onadd}
		>
			<span class="pia pixelart-icons-font-plus" aria-hidden="true"></span>
		</button>
	{/if}
</div>

<style>
	.shop-balance {
		display: flex;
		align-items: center;
		gap: 0.5rem;
		padding: 0.35rem 0.35rem 0.35rem 0.7rem;
		border: 2px solid var(--accent);
		background: var(--surface-deep);
		color: var(--accent);
	}

	.shop-balance-amount {
		display: flex;
		align-items: center;
		gap: 0.4rem;
	}

	/* INFO: a 24px box; the ::before stretches the hit area to 44px. */
	.shop-balance-add {
		position: relative;
		display: inline-flex;
		flex: none;
		align-items: center;
		justify-content: center;
		width: 24px;
		height: 24px;
		padding: 0;
		border: 2px solid var(--accent);
		border-radius: 0;
		background: transparent;
		color: var(--accent);
		font-size: 1rem;
		cursor: pointer;
	}

	.shop-balance-add::before {
		content: "";
		position: absolute;
		top: 50%;
		left: 50%;
		min-width: 44px;
		min-height: 44px;
		transform: translate(-50%, -50%);
	}

	.shop-balance-add:hover {
		background: var(--accent);
		color: var(--surface-deep);
	}

	.shop-balance-add:focus-visible {
		outline: 2px solid var(--text-h);
		outline-offset: 2px;
	}
</style>
