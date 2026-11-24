<!-- The palette tiles above the swatch grid: each palette's colors and name
     on its rarity border. A palette the account cannot use yet is struck but
     stays selectable, so its swatches can prompt a buy. -->
<script lang="ts">
	import PaletteSwatches from "$components/shop/PaletteSwatches.svelte";
	import { shopItemText } from "$components/shop/ItemCard.svelte";
	import { isPaletteLocked } from "$lib/avatar/palettes";
	import type { Palette } from "$lib/avatar/types";
	import { RARITY_COLOURS, paletteRarity } from "$lib/shop/rarity";
	import { storeI18n } from "$stores/i18n.svelte";

	let {
		palettes,
		selected,
		locked,
		label,
		onselect
	}: {
		palettes: Palette[];
		selected: string | undefined;
		locked: ReadonlySet<string>;
		label: string;
		onselect: (paletteId: string) => void;
	} = $props();

	const locale = $derived(storeI18n.locale);
</script>

<div class="palette-picker" role="group" aria-label={label}>
	{#each palettes as palette (palette.id)}
		<button
			type="button"
			class="palette-tile"
			data-palette-id={palette.id}
			data-locked={isPaletteLocked(palette, locked) ? "true" : "false"}
			aria-pressed={palette.id === selected}
			style="--rarity-colour: {RARITY_COLOURS[paletteRarity(palette)]}"
			onclick={() => onselect(palette.id)}
		>
			<PaletteSwatches swatches={palette.swatches} size={8} />
			<span class="palette-tile-name font-tiny">
				{shopItemText(`shop_palette_${palette.id.replaceAll(":", "_")}`, palette.name, locale)}
			</span>
		</button>
	{/each}
</div>

<style>
	/* INFO: the strip wraps inside the pane, never past it; each card keeps
	   one width so the labels line up and none is squeezed by its swatches. */
	.palette-picker {
		display: flex;
		flex-wrap: wrap;
		gap: 0.4rem;
		min-width: 0;
	}

	.palette-tile {
		position: relative;
		display: flex;
		flex: 0 0 auto;
		flex-direction: column;
		align-items: center;
		justify-content: center;
		gap: 0.35rem;
		min-width: 6.5rem;
		min-height: 4.25rem;
		padding: 0.4rem 0.5rem 0.45rem;
		border: 2px solid var(--rarity-colour);
		background: var(--surface-deep);
		color: var(--text);
		cursor: pointer;
		clip-path: none;
	}

	.palette-tile[aria-pressed="true"] {
		border-color: var(--accent);
		background: color-mix(in srgb, var(--accent) 16%, var(--surface-deep));
		box-shadow: 0 0 0 2px var(--accent);
		color: var(--text-h);
	}

	.palette-tile-name {
		position: relative;
		z-index: 1;
		max-width: 100%;
		overflow: hidden;
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 0.75rem;
		/* INFO: the line box must cover the Pypx ink (about 1.3em), or
		   `overflow: hidden` clips the label's bottom row of pixels. */
		line-height: 1.4;
		letter-spacing: 0.04em;
		text-overflow: ellipsis;
		text-transform: uppercase;
		white-space: nowrap;
	}

	.palette-tile[aria-pressed="true"] .palette-tile-name {
		color: var(--text-h);
	}

	/* The same diagonal strike as a locked swatch. */
	.palette-tile[data-locked="true"] {
		opacity: 0.4;
	}

	.palette-tile[data-locked="true"]::after {
		content: "";
		position: absolute;
		inset: 0;
		pointer-events: none;
		background: linear-gradient(
			135deg,
			transparent 45%,
			var(--border) 45%,
			var(--border) 55%,
			transparent 55%
		);
	}

	/* INFO: a phone on its side has little height, so the palettes take one
	   scrolling row instead of a tall wrapped block. */
	@media (orientation: landscape) and (max-height: 520px) {
		.palette-picker {
			flex-wrap: nowrap;
			padding-bottom: 0.3rem;
			overflow-x: auto;
			overscroll-behavior-x: contain;
			scrollbar-width: thin;
		}
	}

	@media (prefers-reduced-motion: reduce) {
		.palette-tile {
			transition: none;
		}
	}
</style>
