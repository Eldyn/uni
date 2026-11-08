<!-- One rule set on the shop shelf: the mods and rarity in a square body, then
     the bottom strip with the name centred above the price or an OWNED ribbon.
     A rule set carries no art, so the card shows text inside the rarity frame. -->
<script lang="ts">
	import BlankIcon from "$components/common/BlankIcon.svelte";
	import RarityFrame from "$components/shop/RarityFrame.svelte";
	import { itemLabelKey, shopItemText } from "$components/shop/ItemCard.svelte";
	import { rarityLabelColour, rarityLabelKey } from "$lib/shop/rarity";
	import { storeI18n } from "$stores/i18n.svelte";
	import type { RuleSetItem } from "$lib/shop/rules";

	let {
		item,
		owned,
		selected,
		onselect,
		shopHref = null,
		shopLabel = "Shop",
		onshop = null
	}: {
		item: RuleSetItem;
		owned: boolean;
		selected: boolean;
		onselect: () => void;
		/** When set on an unowned rule set, renders a link to the Shop. */
		shopHref?: string | null;
		shopLabel?: string;
		/** SPA handler for the Shop link; a plain navigation when absent. */
		onshop?: (() => void) | null;
	} = $props();

	const locale = $derived(storeI18n.locale);
	const currencyName = $derived(shopItemText("shop_currency_name", "Blank", locale));
	const name = $derived(shopItemText(itemLabelKey(item.id), item.name, locale));
	const rarityName = $derived(shopItemText(rarityLabelKey(item.rarity), item.rarity, locale));
	const modsLabel = $derived(
		shopItemText("shop_rule_mods_count", `Mods: ${item.mods.length}`, locale, {
			count: item.mods.length
		})
	);
	const ownedLabel = $derived(shopItemText("shop_owned", "OWNED", locale));

	function activate(event: KeyboardEvent): void {
		if (event.key !== "Enter") return;
		// Stop the browser's own Enter-to-click so onselect fires exactly once.
		event.preventDefault();
		onselect();
	}

	/** Keep the Shop link inside the SPA when the parent supplies a handler. */
	function openShop(event: MouseEvent): void {
		if (!onshop) return;
		event.preventDefault();
		onshop();
	}
</script>

<article class="rule-set-card" data-rule-set-id={item.id}>
	<button
		type="button"
		class="rule-set-card-open"
		data-item-id={item.id}
		data-selected={selected ? "true" : "false"}
		tabindex={selected ? 0 : -1}
		onclick={onselect}
		onkeydown={activate}
	>
		<RarityFrame rarity={item.rarity}>
			<span class="rule-set-body">
				<span class="rule-set-mods">{modsLabel}</span>
				<span class="rule-set-rarity" style="color: {rarityLabelColour(item.rarity)}">
					{rarityName}
				</span>
			</span>
			<span class="rule-set-footer">
				<span class="rule-set-name">{name}</span>
				<span class="rule-set-meta">
					{#if owned}
						<span class="rule-set-owned">{ownedLabel}</span>
					{:else}
						<span class="rule-set-price"><BlankIcon label={currencyName} />{item.price}</span>
					{/if}
				</span>
			</span>
		</RarityFrame>
	</button>

	{#if !owned && shopHref}
		<a class="rule-set-shop font-tiny" href={shopHref} onclick={openShop}>{shopLabel}</a>
	{/if}
</article>

<style>
	.rule-set-card {
		position: relative;
		display: flex;
		min-width: 0;
	}

	.rule-set-card-open {
		display: block;
		width: 100%;
		padding: 0;
		border: none;
		background: none;
		color: var(--text);
		cursor: pointer;
		clip-path: none;
	}

	.rule-set-card-open :global(.rarity-frame) {
		aspect-ratio: 1;
		background: repeating-linear-gradient(
			135deg,
			color-mix(in srgb, var(--rarity-colour) 22%, var(--surface-deep)) 0 9px,
			color-mix(in srgb, var(--rarity-colour) 8%, var(--surface-deep)) 9px 18px
		);
		transition:
			transform 0.12s ease,
			box-shadow 0.12s ease,
			filter 0.12s ease;
	}

	.rule-set-card-open:hover :global(.rarity-frame),
	.rule-set-card-open:focus-visible :global(.rarity-frame) {
		filter: brightness(1.12);
		transform: translateY(-2px);
		box-shadow: 0 0 14px color-mix(in srgb, var(--rarity-colour) 65%, transparent);
	}

	.rule-set-name {
		display: block;
		padding: 0 0 0.1rem;
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 0.8rem;
		line-height: 1.15;
		letter-spacing: 0.04em;
		text-align: center;
		text-transform: uppercase;
		overflow-wrap: anywhere;
		color: var(--text-h);
	}

	.rule-set-body {
		display: flex;
		flex-direction: column;
		align-items: center;
		justify-content: center;
		gap: 0.25rem;
		width: 100%;
		aspect-ratio: 1;
		padding: 0.5rem 0.5rem 3.6rem;
	}

	.rule-set-mods {
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 1rem;
		letter-spacing: 0.04em;
		color: var(--text-h);
	}

	.rule-set-rarity {
		font-family: var(--tiny);
		font-size: 0.8rem;
		text-transform: uppercase;
		letter-spacing: 0.08em;
	}

	.rule-set-footer {
		position: absolute;
		right: 0;
		bottom: 0;
		left: 0;
		z-index: 2;
		display: flex;
		flex-direction: column;
		padding: 0.3rem 0.45rem 0.35rem;
		background: color-mix(in srgb, var(--surface-deep) 86%, transparent);
	}

	.rule-set-meta {
		display: flex;
		align-items: center;
	}

	.rule-set-price,
	.rule-set-owned {
		display: flex;
		align-items: center;
		gap: 0.3rem;
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 0.85rem;
		color: var(--accent);
	}

	.rule-set-owned {
		letter-spacing: 0.06em;
	}

	.rule-set-shop {
		position: absolute;
		right: 0.35rem;
		bottom: 0.35rem;
		z-index: 3;
		padding: 0.1rem 0.35rem;
		border: 1px solid var(--accent);
		background: var(--surface-deep);
		color: var(--accent);
		letter-spacing: 0.06em;
		text-decoration: none;
	}

	.rule-set-shop:hover,
	.rule-set-shop:focus-visible {
		background: color-mix(in srgb, var(--accent) 22%, var(--surface-deep));
	}
</style>
