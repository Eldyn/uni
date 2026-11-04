<!-- One paid palette on the shop stage: its swatch strip, then the bottom
     strip with the name centred above the palette price or an OWNED ribbon. -->
<script lang="ts">
	import RarityFrame from "$components/shop/RarityFrame.svelte";
	import BlankIcon from "$components/common/BlankIcon.svelte";
	import PalettePreview from "$components/shop/PalettePreview.svelte";
	import { shopItemText } from "$components/shop/ItemCard.svelte";
	import { isPaletteOwned, palettePrice } from "$lib/avatar/palettes";
	import { paletteRarity } from "$lib/shop/rarity";
	import type { Loadout, Palette } from "$lib/avatar/types";
	import { storeI18n } from "$stores/i18n.svelte";

	const CARD_CELL_SIZE = 14;

	let {
		palette,
		owned,
		viewer,
		selected,
		onselect
	}: {
		palette: Palette;
		/** The account's owned ids. */
		owned: ReadonlySet<string>;
		/** The viewer's saved look, handed to the preview. */
		viewer: Loadout;
		selected: boolean;
		onselect: () => void;
	} = $props();

	const locale = $derived(storeI18n.locale);
	const currencyName = $derived(shopItemText("shop_currency_name", "Blank", locale));
	const paletteKey = $derived(`shop_palette_${palette.id.replaceAll(":", "_")}`);
	const name = $derived(shopItemText(paletteKey, palette.name, locale));
	const ownedLabel = $derived(shopItemText("shop_owned", "OWNED", locale));
	const isOwned = $derived(isPaletteOwned(palette, owned));
	const price = $derived(palettePrice(palette));

	function activate(event: KeyboardEvent): void {
		if (event.key !== "Enter") return;
		event.preventDefault();
		onselect();
	}
</script>

<button
	type="button"
	class="palette-card"
	data-item-id={palette.id}
	data-selected={selected ? "true" : "false"}
	tabindex={selected ? 0 : -1}
	onclick={onselect}
	onkeydown={activate}
>
	<RarityFrame rarity={paletteRarity(palette)}>
		<span class="palette-card-art" aria-hidden="true">
			<PalettePreview {palette} mode="strip" {viewer} {owned} cellSize={CARD_CELL_SIZE} />
		</span>
		<span class="palette-card-footer">
			<span class="palette-card-name font-tiny">{name}</span>
			<span class="palette-card-meta">
				{#if isOwned}
					<span class="palette-card-owned font-tiny">{ownedLabel}</span>
				{:else if price !== null}
					<span class="palette-card-price font-pixel">
						<BlankIcon label={currencyName} />{price}
					</span>
				{/if}
			</span>
		</span>
	</RarityFrame>
</button>

<style>
	.palette-card {
		display: block;
		width: 100%;
		padding: 0;
		border: none;
		background: none;
		color: var(--text);
		cursor: pointer;
		clip-path: none;
	}

	.palette-card :global(.rarity-frame) {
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

	.palette-card:hover :global(.rarity-frame),
	.palette-card:focus-visible :global(.rarity-frame) {
		filter: brightness(1.12);
		transform: translateY(-2px);
		box-shadow: 0 0 14px color-mix(in srgb, var(--rarity-colour) 65%, transparent);
	}

	.palette-card-art {
		display: grid;
		grid-template-columns: minmax(0, 1fr);
		place-items: center;
		width: 100%;
		aspect-ratio: 1;
		overflow: hidden;
	}

	.palette-card-art :global(.palette-strip) {
		justify-content: center;
	}

	.palette-card-footer {
		position: absolute;
		right: 0;
		bottom: 0;
		left: 0;
		z-index: 2;
		display: flex;
		flex-direction: column;
		padding: 0.3rem 0.4rem 0.35rem;
		background: color-mix(in srgb, var(--surface-deep) 86%, transparent);
	}

	.palette-card-meta {
		display: flex;
		align-items: center;
	}

	.palette-card-name {
		padding: 0 0 0.1rem;
		overflow-wrap: anywhere;
		text-align: center;
		color: var(--text-h);
	}

	.palette-card-price,
	.palette-card-owned {
		display: flex;
		align-items: center;
		gap: 0.3rem;
		font-size: 0.85rem;
	}

	.palette-card-price {
		color: var(--accent);
	}

	.palette-card-owned {
		color: var(--accent);
		letter-spacing: 0.06em;
	}

	@media (prefers-reduced-motion: reduce) {
		.palette-card :global(.rarity-frame) {
			transition: none;
		}

		.palette-card:hover :global(.rarity-frame),
		.palette-card:focus-visible :global(.rarity-frame) {
			transform: none;
		}
	}
</style>
