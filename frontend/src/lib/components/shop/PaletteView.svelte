<!-- The shop palette view: the bare base body cycling through the palette's
     colours, the viewer's items in its first colour, the swatch strip with
     each colour's name, the info (name, rarity) and the action bar (buy or
     owned). It mirrors the item view's layout: wide or landscape containers
     put the stage left and the info right; narrow ones stack them and keep
     the action bar stuck to the bottom. Palettes have no wishlist. -->
<script lang="ts">
	import { onMount } from "svelte";
	import BlankIcon from "$components/common/BlankIcon.svelte";
	import { shopItemText } from "$components/shop/ItemCard.svelte";
	import PalettePreview, { visibleSwatches } from "$components/shop/PalettePreview.svelte";
	import { isPaletteOwned, palettePrice } from "$lib/avatar/palettes";
	import type { Loadout, Palette } from "$lib/avatar/types";
	import { paletteRarity, rarityLabelColour, rarityLabelKey } from "$lib/shop/rarity";
	import { swatchName } from "$lib/shop/swatchText";
	import { storeI18n } from "$stores/i18n.svelte";

	const STAGE_SPRITE_SIZE = 192;

	let {
		palette,
		owned,
		viewer,
		onbuy,
		onclose
	}: {
		palette: Palette;
		/** The account's owned ids: the palette's own state and the sample items. */
		owned: ReadonlySet<string>;
		/** The viewer's saved look: the previews use its body. */
		viewer: Loadout;
		/** Opens the purchase modal. */
		onbuy: () => void;
		onclose: () => void;
	} = $props();

	let heading = $state<HTMLHeadingElement | null>(null);

	const locale = $derived(storeI18n.locale);
	const paletteKey = $derived(`shop_palette_${palette.id.replaceAll(":", "_")}`);
	const name = $derived(shopItemText(paletteKey, palette.name, locale));
	const rarity = $derived(paletteRarity(palette));
	const rarityName = $derived(shopItemText(rarityLabelKey(rarity), rarity, locale));
	const swatches = $derived(visibleSwatches(palette.swatches));
	const paletteOwned = $derived(isPaletteOwned(palette, owned));
	const price = $derived(palettePrice(palette));

	const currencyName = $derived(shopItemText("shop_currency_name", "Blank", locale));
	const buyLabel = $derived(shopItemText("shop_buy", "BUY", locale));
	const ownedLabel = $derived(shopItemText("shop_owned", "OWNED", locale));
	const closeLabel = $derived(shopItemText("shop_view_close", "Back to shop", locale));

	onMount(() => {
		heading?.focus({ preventScroll: true });
	});
</script>

<section class="palette-view" aria-label={name}>
	<div class="view-scroll">
		<div class="view-top">
			<button type="button" class="btn-ghost view-close" onclick={onclose}>
				<span class="pixelart-icons-font-chevron-left-2" aria-hidden="true"></span>
				{closeLabel}
			</button>
		</div>

		<div class="view-stage-column">
			<div class="view-stage">
				<PalettePreview {palette} mode="cycle" {viewer} {owned} size={STAGE_SPRITE_SIZE} />
			</div>
		</div>

		<div class="view-info">
			<h2 class="view-name font-heading" tabindex="-1" bind:this={heading}>{name}</h2>
			<p
				class="view-rarity font-tiny"
				style:color={rarityLabelColour(rarity, "var(--backdrop-text)")}
			>
				{rarityName}
			</p>

			<PalettePreview {palette} mode="samples" {viewer} {owned} />

			<div class="view-strip">
				<PalettePreview {palette} mode="strip" {viewer} {owned} />
				<ul class="swatch-names font-tiny">
					{#each swatches as swatch (swatch.id)}
						<li>
							<span class="swatch-chip" style="--swatch: {swatch.hex}" aria-hidden="true"></span>
							{swatchName(swatch.id)}
						</li>
					{/each}
				</ul>
			</div>
		</div>

		{#if paletteOwned || price !== null}
			<div class="action-bar">
				{#if paletteOwned}
					<button type="button" class="btn item-action" data-state="owned" disabled>
						<span class="action-label">{ownedLabel}</span>
					</button>
				{:else}
					<button type="button" class="btn item-action" data-state="buy" onclick={onbuy}>
						<span class="action-label">{buyLabel}</span>
						<span class="action-price">
							<BlankIcon label={currencyName} />{price}
						</span>
					</button>
				{/if}
			</div>
		{/if}
	</div>
</section>

<style>
	/* INFO: like the item view, the view flexes into the shop pane and is a
	   size container, so the stage is sized by the pane's height (cqh). */
	.palette-view {
		container-type: size;
		container-name: palette-view;
		display: flex;
		flex: 1 1 0;
		flex-direction: column;
		width: 100%;
		height: 100%;
		min-width: 0;
		min-height: 0;
	}

	/* INFO: the action bar is a direct child of this scroller, so its sticky
	   range is the whole scroll content. */
	.view-scroll {
		display: flex;
		flex: 1 1 0;
		flex-direction: column;
		gap: 1rem;
		min-height: 0;
		padding: 0.5rem 0.75rem 0;
		overflow-x: hidden;
		overflow-y: auto;
	}

	.view-top {
		display: flex;
	}

	.view-close {
		display: inline-flex;
		align-items: center;
		gap: 0.4rem;
		min-height: 44px;
		padding: 0.5rem 0.75rem;
		color: var(--backdrop-accent);
	}

	.view-stage-column {
		display: flex;
		flex-direction: column;
		align-items: center;
		min-width: 0;
	}

	/* INFO: the avatar stage is frameless by the owner's rule. */
	.view-stage {
		display: grid;
		place-items: center;
		width: min(100%, 50cqh);
		aspect-ratio: 1;
	}

	.view-info {
		display: flex;
		flex-direction: column;
		align-items: flex-start;
		gap: 0.75rem;
		padding-bottom: 1rem;
	}

	.view-name {
		margin: 0;
		min-width: 0;
		overflow-wrap: anywhere;
		font-size: 1.25rem;
		color: var(--backdrop-text-h);
	}

	/* INFO: the title only takes focus from script (on open, after a buy). */
	.view-name:focus,
	.view-name:focus-visible {
		outline: none;
	}

	.view-rarity {
		margin: -0.5rem 0 0;
		text-transform: uppercase;
		letter-spacing: 0.08em;
	}

	.view-strip {
		display: flex;
		flex-direction: column;
		gap: 0.5rem;
		width: 100%;
	}

	.swatch-names {
		display: flex;
		flex-wrap: wrap;
		gap: 0.25rem 0.75rem;
		margin: 0;
		padding: 0;
		list-style: none;
		color: var(--backdrop-text);
	}

	.swatch-names li {
		display: flex;
		align-items: center;
		gap: 0.3rem;
	}

	.swatch-chip {
		width: 0.7rem;
		height: 0.7rem;
		border: 1px solid var(--border);
		background: var(--swatch);
	}

	/* INFO: the chat launcher (ChatDock.svelte: w-12, right-4 plus the right
	   safe area) floats over the bottom-right corner on every layout, so the
	   bar keeps that footprint free and the price is never covered. The bar
	   has no fill, so only its opaque button takes clicks. */
	.action-bar {
		--chat-launcher-reserve: calc(3rem + 1rem + env(safe-area-inset-right, 0px));

		position: sticky;
		bottom: 0;
		z-index: 2;
		display: flex;
		align-items: stretch;
		gap: 0.5rem;
		margin-top: auto;
		padding: 0.75rem 0 calc(0.75rem + env(safe-area-inset-bottom, 0px));
		padding-inline-end: var(--chat-launcher-reserve);
		pointer-events: none;
	}

	.action-bar > * {
		pointer-events: auto;
	}

	.item-action {
		display: flex;
		flex: 1;
		align-items: center;
		justify-content: space-between;
		gap: 0.75rem;
		min-height: 44px;
		padding: 0.5rem 1rem;
	}

	.item-action[data-state="owned"] {
		justify-content: center;
	}

	/* INFO: the global half-opacity would let the shader show through the
	   button; this opaque mix is the fill it had on the old bar. */
	.item-action:disabled {
		opacity: 1;
		background: color-mix(in srgb, var(--accent) 50%, var(--bg));
	}

	.action-label {
		text-transform: uppercase;
		letter-spacing: 0.06em;
	}

	.action-price {
		display: flex;
		align-items: center;
		gap: 0.3rem;
		font-family: var(--pypx);
		font-weight: 800;
	}

	/* INFO: wide or landscape views put the stage left and the close button,
	   the info and the action bar right. Only the info scrolls. */
	@container palette-view (min-width: 640px) or ((orientation: landscape) and (min-width: 480px)) {
		.view-scroll {
			--stage-size: min(calc(100cqh - 1.25rem), 50cqw);

			display: grid;
			grid-template-columns: auto minmax(0, 1fr);
			grid-template-rows: auto minmax(0, 1fr) auto;
			grid-template-areas:
				"stage top"
				"stage info"
				"stage bar";
			gap: 0.5rem 1.5rem;
			overflow: hidden;
		}

		.view-top {
			grid-area: top;
		}

		.view-stage-column {
			grid-area: stage;
			align-self: start;
		}

		.view-stage {
			width: var(--stage-size);
		}

		.view-info {
			grid-area: info;
			min-height: 0;
			overflow-y: auto;
		}

		.action-bar {
			grid-area: bar;
		}
	}
</style>
