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
			<span class="shop-balance-add-box pixel-bordered" aria-hidden="true">
				<span class="pia pixelart-icons-font-plus"></span>
			</span>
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

	/* INFO: the button is the 44px hit area. Negative margins shrink its     */
	/* layout footprint to the 24px box, so the chip keeps its size. The left */
	/* side reaches less far than the gap, so it never covers the amount.     */
	.shop-balance-add {
		--hit-reach-left: 6px;
		display: inline-flex;
		flex: none;
		align-items: center;
		justify-content: flex-start;
		width: 44px;
		height: 44px;
		margin: -10px -14px -10px calc(-1 * var(--hit-reach-left));
		padding: 0 0 0 var(--hit-reach-left);
		border: none;
		background: transparent;
		color: var(--accent);
		font-size: 1rem;
		cursor: pointer;
	}

	.shop-balance-add-box {
		display: inline-flex;
		align-items: center;
		justify-content: center;
		width: 24px;
		height: 24px;
		--pc-border: var(--accent);
		--pc-fill: var(--surface-deep);
	}

	.shop-balance-add:hover .shop-balance-add-box {
		--pc-fill: var(--accent);
		color: var(--surface-deep);
	}

	.shop-balance-add:focus-visible {
		outline: none;
		box-shadow: none;
	}

	/* INFO: the button's notch clip hides an outline, so focus draws a       */
	/* thicker border inside the box.                                         */
	.shop-balance-add:focus-visible .shop-balance-add-box {
		--pc-border: var(--text-h);
		--pc-width: 4px;
	}
</style>
