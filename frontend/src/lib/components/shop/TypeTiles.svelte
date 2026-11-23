<!-- The shop home type tiles: one notched, bordered button per shop type, its
     glyph and label in the type colour. The row scrolls sideways when it does
     not fit. Pressing a tile asks the screen to open that type. -->
<script lang="ts">
	import { shopItemText } from "$components/shop/ItemCard.svelte";
	import { SHOP_TYPE_META, type ShopType } from "$lib/shop/itemTypes";
	import { storeI18n } from "$stores/i18n.svelte";

	let {
		types,
		onselect
	}: {
		types: ShopType[];
		onselect: (type: ShopType) => void;
	} = $props();

	const locale = $derived(storeI18n.locale);
	const groupLabel = $derived(shopItemText("shop_types_label", "Browse by type", locale));
</script>

<div class="type-tiles" role="group" aria-label={groupLabel}>
	{#each types as type (type)}
		{@const meta = SHOP_TYPE_META[type]}
		<button
			type="button"
			class="type-tile pixel-bordered"
			data-type={type}
			style="--type-colour: {meta.color}"
			onclick={() => onselect(type)}
		>
			<span class="type-glyph pixelart-icons-font-{meta.glyph}" aria-hidden="true"></span>
			<span class="type-label">{shopItemText(meta.labelKey, meta.fallback, locale)}</span>
		</button>
	{/each}
</div>

<style>
	.type-tiles {
		display: flex;
		gap: 0.5rem;
		min-width: 0;
		overflow-x: auto;
		overscroll-behavior-x: contain;
		scroll-snap-type: x proximity;
		scrollbar-width: none;
	}

	.type-tiles::-webkit-scrollbar {
		display: none;
	}

	.type-tile {
		display: inline-flex;
		flex: 1 0 auto;
		align-items: center;
		justify-content: center;
		gap: 0.5rem;
		min-width: 7.5rem;
		min-height: 44px;
		padding: 0.5rem 1rem;
		--pc-border: var(--type-colour);
		--pc-fill: color-mix(in srgb, var(--type-colour) 12%, var(--surface-deep));
		color: var(--type-colour);
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 0.9rem;
		line-height: 1;
		letter-spacing: 0.08em;
		text-transform: uppercase;
		white-space: nowrap;
		cursor: pointer;
		scroll-snap-align: start;
	}

	.type-glyph {
		font-size: 1.25rem;
	}

	.type-tile:hover {
		--pc-fill: color-mix(in srgb, var(--type-colour) 24%, var(--surface-deep));
	}

	/* INFO: the notch rings sit behind the content, so draw the focus inside. */
	.type-tile:focus-visible {
		outline: 2px solid var(--accent);
		outline-offset: -6px;
		--pc-fill: color-mix(in srgb, var(--type-colour) 24%, var(--surface-deep));
	}
</style>
