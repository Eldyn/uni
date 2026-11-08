<!-- A rule-set hero tile: a [RULESET] badge over the rule set name and its mod
     count on the rarity stripes, and the price bottom right with the Blank
     icon (or an OWNED ribbon). A rule set has no art, so the tile shows text
     only. The whole tile opens the rule set. -->
<script lang="ts">
	import PriceTag from "$components/shop/PriceTag.svelte";
	import RarityFrame from "$components/shop/RarityFrame.svelte";
	import { itemLabelKey, shopItemText } from "$components/shop/ItemCard.svelte";
	import type { RuleSetItem } from "$lib/shop/rules";
	import { storeI18n } from "$stores/i18n.svelte";

	let {
		item,
		owned,
		onselect,
		size = "small"
	}: {
		item: RuleSetItem;
		owned: boolean;
		onselect?: () => void;
		size?: "large" | "small";
	} = $props();

	const locale = $derived(storeI18n.locale);
	const name = $derived(shopItemText(itemLabelKey(item.id), item.name, locale));
	const badge = $derived(shopItemText("shop_hero_ruleset", "RULESET", locale));
	const modsLabel = $derived(
		shopItemText("shop_rule_mods_count", `Mods: ${item.mods.length}`, locale, {
			count: item.mods.length
		})
	);
	const ownedLabel = $derived(shopItemText("shop_owned", "OWNED", locale));
</script>

<article
	class="rule-set-hero"
	data-hero-id={item.id}
	data-featured-id={item.id}
	data-hero-kind="rule"
	data-size={size}
>
	<RarityFrame rarity={item.rarity} class="hero-frame">
		<span class="rule-hero-body">
			<span class="rule-hero-badge pixel-bordered" aria-hidden="true">[{badge}]</span>
			<span class="rule-hero-name">{name}</span>
			<span class="rule-hero-mods">{modsLabel}</span>
		</span>

		{#if owned}
			<span class="rule-hero-owned">{ownedLabel}</span>
		{:else}
			<span class="rule-hero-price"><PriceTag {item} /></span>
		{/if}

		{#if onselect}
			<button type="button" class="rule-hero-open" aria-label={name} onclick={onselect}></button>
		{/if}
	</RarityFrame>
</article>

<style>
	.rule-set-hero {
		position: relative;
		display: flex;
		min-width: 0;
		min-height: 0;
	}

	.rule-set-hero[data-size="large"] {
		min-height: clamp(14rem, 34vh, 22rem);
	}

	.rule-set-hero[data-size="small"] {
		min-height: 6rem;
	}

	.rule-set-hero :global(.hero-frame) {
		flex: 1;
		background: repeating-linear-gradient(
			135deg,
			color-mix(in srgb, var(--rarity-colour) 22%, var(--surface-deep)) 0 9px,
			color-mix(in srgb, var(--rarity-colour) 8%, var(--surface-deep)) 9px 18px
		);
	}

	.rule-hero-body {
		position: absolute;
		inset: 0;
		display: flex;
		flex-direction: column;
		align-items: center;
		justify-content: center;
		gap: 0.35rem;
		padding: 0.5rem 0.5rem 2rem;
		text-align: center;
		pointer-events: none;
	}

	.rule-hero-badge {
		padding: 0.1rem 0.4rem;
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 0.7rem;
		letter-spacing: 0.08em;
		--pc-fill: var(--surface-deep);
		--pc-border: var(--rarity-colour);
		color: var(--rarity-colour);
	}

	.rule-hero-name {
		font-family: var(--pypx);
		font-weight: 800;
		line-height: 1.2;
		letter-spacing: 0.04em;
		text-transform: uppercase;
		overflow-wrap: anywhere;
		color: var(--text-h);
	}

	.rule-set-hero[data-size="large"] .rule-hero-name {
		font-size: 1.5rem;
	}

	.rule-set-hero[data-size="small"] .rule-hero-name {
		display: -webkit-box;
		-webkit-box-orient: vertical;
		-webkit-line-clamp: 2;
		line-clamp: 2;
		overflow: hidden;
	}

	.rule-hero-mods {
		font-family: var(--tiny);
		font-size: 0.8rem;
		letter-spacing: 0.08em;
		text-transform: uppercase;
		color: var(--text);
	}

	/* INFO: a small tile has no room for the mods line above the price. */
	.rule-set-hero[data-size="small"] .rule-hero-mods {
		display: none;
	}

	.rule-hero-price,
	.rule-hero-owned {
		position: absolute;
		bottom: 0;
		display: flex;
		align-items: center;
		gap: 0.3rem;
		padding: 0.35rem 0.5rem;
		font-family: var(--pypx);
		font-weight: 800;
		pointer-events: none;
		color: var(--accent);
	}

	.rule-hero-price {
		right: 0;
	}

	.rule-hero-owned {
		left: 0;
		letter-spacing: 0.06em;
	}

	.rule-hero-open {
		position: absolute;
		inset: 0;
		z-index: 3;
		min-height: 44px;
		padding: 0;
		border: none;
		background: transparent;
		cursor: pointer;
		clip-path: none;
	}

	.rule-hero-open:focus-visible {
		outline: 2px solid var(--accent);
		outline-offset: -4px;
	}
</style>
