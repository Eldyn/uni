<!-- The My Collection Palettes section: an Owned grid of the paid palettes
     the account owns and an All grid of every paid palette, each tile a
     swatch strip and a name, a locked one with its price. Each grid keeps one
     tab stop that the arrow keys move. An empty Owned grid points to the Shop.
     The picked palette shows its hue cycle, name and an Owned or Buy action;
     the caller runs the purchase. The starter palette is never listed. -->
<script lang="ts">
	import BlankIcon from "$components/common/BlankIcon.svelte";
	import { shopItemText } from "$components/shop/ItemCard.svelte";
	import PalettePreview from "$components/shop/PalettePreview.svelte";
	import { getCatalogue } from "$lib/avatar/catalogue";
	import { isPaletteOwned, palettePrice } from "$lib/avatar/palettes";
	import type { Loadout, Palette } from "$lib/avatar/types";
	import {
		compareRarity,
		paletteRarity,
		rarityLabelColour,
		rarityLabelKey
	} from "$lib/shop/rarity";
	import { rovingFocus } from "$lib/shop/rovingFocus";
	import { storeI18n } from "$stores/i18n.svelte";
	import { storeNavigation } from "$stores/navigation.svelte";

	type Block = "owned" | "all";

	const TILE_CELL_SIZE = 12;
	const CYCLE_SPRITE_SIZE = 64;

	let {
		viewer,
		owned,
		selectedId = null,
		onselect,
		onbuy
	}: {
		/** The viewer's saved look; the previews use its storefront body. */
		viewer: Loadout;
		/** The account's owned ids. */
		owned: ReadonlySet<string>;
		/** The palette the caller has picked, drawn with the accent border. */
		selectedId?: string | null;
		onselect: (palette: Palette) => void;
		/** Called by the Buy action of a picked palette the account lacks. */
		onbuy?: (palette: Palette) => void;
	} = $props();

	const sectionId = $props.id();
	const locale = $derived(storeI18n.locale);

	/** Paid palettes on sale or owned, lowest rarity first. */
	const palettes = $derived(
		getCatalogue()
			.palettes.filter((palette) => palette.starter !== true)
			.filter((palette) => palettePrice(palette) !== null || isPaletteOwned(palette, owned))
			.sort((a, b) => compareRarity(paletteRarity(a), paletteRarity(b)))
	);
	const blocks = $derived<Record<Block, Palette[]>>({
		owned: palettes.filter((palette) => isPaletteOwned(palette, owned)),
		all: palettes
	});
	const selected = $derived(palettes.find((palette) => palette.id === selectedId) ?? null);

	let activeIndex = $state<Record<Block, number>>({ owned: 0, all: 0 });

	function isTabStop(block: Block, index: number): boolean {
		return index === Math.min(activeIndex[block], blocks[block].length - 1);
	}

	function paletteName(palette: Palette): string {
		return shopItemText(`shop_palette_${palette.id.replaceAll(":", "_")}`, palette.name, locale);
	}

	function tileLabel(palette: Palette): string {
		const parts = [paletteName(palette)];
		const price = palettePrice(palette);
		if (!isPaletteOwned(palette, owned)) {
			parts.push(shopItemText("collection_tile_locked", "Locked", locale));
			if (price !== null) parts.push(`${price} ${currencyName}`);
		}
		return parts.join(", ");
	}

	const ownedTitle = $derived(shopItemText("collection_owned", "Owned", locale));
	const allTitle = $derived(shopItemText("collection_all", "All", locale));
	const emptyOwnedText = $derived(shopItemText("collection_empty_owned", "Nothing yet.", locale));
	const browseShopLabel = $derived(shopItemText("collection_browse_shop", "Browse Shop", locale));
	const buyLabel = $derived(shopItemText("collection_buy", "Buy", locale));
	const currencyName = $derived(shopItemText("shop_currency_name", "Blank", locale));
	const selectedPrice = $derived(selected ? palettePrice(selected) : null);
	const selectedOwned = $derived(selected ? isPaletteOwned(selected, owned) : false);
</script>

{#snippet paletteGrid(block: Block, headingId: string)}
	<div
		class="palette-grid"
		role="list"
		aria-labelledby={headingId}
		{@attach rovingFocus({
			selector: ".palette-tile",
			grid: true,
			onactive: (index) => (activeIndex[block] = index)
		})}
	>
		{#each blocks[block] as palette, index (palette.id)}
			{@const isOwned = isPaletteOwned(palette, owned)}
			{@const price = palettePrice(palette)}
			<div class="palette-slot" role="listitem">
				<button
					type="button"
					class="palette-tile"
					data-palette-id={palette.id}
					data-state={isOwned ? "owned" : "locked"}
					data-selected={palette.id === selectedId ? "true" : "false"}
					aria-pressed={palette.id === selectedId}
					aria-label={tileLabel(palette)}
					tabindex={isTabStop(block, index) ? 0 : -1}
					onclick={() => onselect(palette)}
				>
					<span class="palette-tile-art" aria-hidden="true">
						<PalettePreview {palette} mode="strip" {viewer} {owned} cellSize={TILE_CELL_SIZE} />
					</span>
					<span class="palette-tile-strip" aria-hidden="true">
						<span class="palette-tile-name">{paletteName(palette)}</span>
						{#if !isOwned && price !== null}
							<span class="palette-tile-price"><BlankIcon />{price}</span>
						{/if}
					</span>
				</button>
			</div>
		{/each}
	</div>
{/snippet}

<div class="palette-section">
	<section class="collection-block" aria-labelledby="{sectionId}-owned">
		<h2 class="collection-heading" id="{sectionId}-owned">{ownedTitle}</h2>
		{#if blocks.owned.length > 0}
			{@render paletteGrid("owned", `${sectionId}-owned`)}
		{:else}
			<div class="owned-empty pixel-bordered">
				<p class="owned-empty-text">{emptyOwnedText}</p>
				<button
					type="button"
					class="browse-shop pixel-bordered"
					onclick={() => storeNavigation.goto("shop")}
				>
					<span>{browseShopLabel}</span>
					<span class="pixelart-icons-font-chevron-right" aria-hidden="true"></span>
				</button>
			</div>
		{/if}
	</section>

	<section class="collection-block" aria-labelledby="{sectionId}-all">
		<h2 class="collection-heading" id="{sectionId}-all">{allTitle}</h2>
		{@render paletteGrid("all", `${sectionId}-all`)}
	</section>

	{#if selected}
		<div class="palette-action">
			<div class="action-stage">
				<PalettePreview palette={selected} mode="cycle" {viewer} {owned} size={CYCLE_SPRITE_SIZE} />
			</div>
			<div class="action-info">
				<p class="action-name">{paletteName(selected)}</p>
				<span
					class="action-rarity pixel-bordered"
					style="--pc-fill: {rarityLabelColour(paletteRarity(selected))}"
				>
					{shopItemText(rarityLabelKey(paletteRarity(selected)), paletteRarity(selected), locale)}
				</span>
			</div>
			{#if selectedOwned}
				<button type="button" class="btn-secondary action-primary" disabled>{ownedTitle}</button>
			{:else if selectedPrice !== null}
				<button
					type="button"
					class="btn action-primary"
					aria-label="{buyLabel}, {selectedPrice} {currencyName}"
					onclick={() => onbuy?.(selected)}
				>
					<span>{buyLabel}</span>
					<BlankIcon />
					<span>{selectedPrice}</span>
				</button>
			{/if}
		</div>
	{/if}
</div>

<style>
	.palette-section {
		display: flex;
		flex-direction: column;
		gap: 1.5rem;
		min-width: 0;
	}

	.collection-block {
		display: flex;
		flex-direction: column;
		gap: 0.75rem;
		min-width: 0;
	}

	.collection-heading {
		margin: 0;
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 1.1rem;
		letter-spacing: 0.08em;
		text-transform: uppercase;
		overflow-wrap: anywhere;
		color: var(--backdrop-text-h);
	}

	.palette-grid {
		display: grid;
		grid-template-columns: repeat(auto-fill, minmax(8.5rem, 1fr));
		gap: 0.75rem;
	}

	.palette-slot {
		display: flex;
		min-width: 0;
	}

	.palette-tile {
		--tile-border: var(--border);

		display: flex;
		flex: 1;
		flex-direction: column;
		min-width: 44px;
		min-height: 44px;
		padding: 0;
		border: 2px solid var(--tile-border);
		background: var(--surface-deep);
		color: var(--text);
		cursor: pointer;
		text-align: center;
		/* A tile is a square, so it opts out of the global notch clip. */
		clip-path: none;
		transition:
			transform 0.12s ease,
			filter 0.12s ease;
	}

	.palette-tile[data-selected="true"] {
		--tile-border: var(--accent);
	}

	.palette-tile:hover,
	.palette-tile:focus-visible {
		filter: brightness(1.12);
		transform: translateY(-2px);
	}

	.palette-tile:focus-visible {
		outline: 2px solid var(--accent);
		outline-offset: -6px;
	}

	.palette-tile-art {
		display: grid;
		grid-template-columns: minmax(0, 1fr);
		place-items: center;
		width: 100%;
		aspect-ratio: 2;
		padding: 0.5rem;
		overflow: hidden;
	}

	.palette-tile-art :global(.palette-strip) {
		justify-content: center;
	}

	.palette-tile-strip {
		display: flex;
		flex-direction: column;
		align-items: center;
		gap: 0.15rem;
		padding: 0.25rem 0.3rem 0.3rem;
		background: color-mix(in srgb, var(--surface) 86%, transparent);
	}

	.palette-tile-name {
		max-width: 100%;
		overflow: hidden;
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 0.75rem;
		line-height: 1.15;
		letter-spacing: 0.04em;
		text-overflow: ellipsis;
		text-transform: uppercase;
		white-space: nowrap;
		color: var(--text-h);
	}

	.palette-tile-price {
		display: flex;
		align-items: center;
		gap: 0.25rem;
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 0.75rem;
		color: var(--accent);
	}

	.owned-empty {
		display: flex;
		flex-wrap: wrap;
		align-items: center;
		justify-content: space-between;
		gap: 0.75rem;
		padding: 1rem;
		--pc-border: var(--border);
		--pc-fill: var(--surface-deep);
	}

	.owned-empty-text {
		margin: 0;
		font-family: var(--tiny);
		font-size: 0.9rem;
		color: var(--text);
	}

	.browse-shop {
		display: inline-flex;
		flex: 0 0 auto;
		align-items: center;
		gap: 0.3rem;
		min-width: 44px;
		min-height: 44px;
		padding: 0 0.75rem;
		--pc-border: var(--accent);
		--pc-fill: var(--surface-deep);
		color: var(--accent);
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 0.8rem;
		letter-spacing: 0.06em;
		text-transform: uppercase;
		white-space: nowrap;
		cursor: pointer;
	}

	.browse-shop:hover {
		--pc-fill: color-mix(in srgb, var(--accent) 18%, var(--surface-deep));
		color: var(--accent-h);
	}

	/* INFO: the notch clip hides an outside outline, so draw it inside. */
	.browse-shop:focus-visible {
		outline: 2px solid var(--accent);
		outline-offset: -6px;
	}

	.palette-action {
		position: sticky;
		bottom: 0;
		z-index: 2;
		display: flex;
		flex-wrap: wrap;
		align-items: center;
		gap: 0.75rem;
		padding: 0.75rem;
		border: 2px solid var(--border);
		/* INFO: not fully opaque on purpose: Chrome culls the backdrop canvas
		   under an opaque layer at a wrong offset and leaves a flat hole. */
		background: color-mix(in srgb, var(--surface) 97%, transparent);
	}

	.action-stage {
		flex: 0 0 auto;
	}

	.action-info {
		display: flex;
		flex: 1 1 8rem;
		flex-direction: column;
		align-items: flex-start;
		gap: 0.3rem;
		min-width: 0;
	}

	.action-name {
		margin: 0;
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 1rem;
		letter-spacing: 0.06em;
		text-transform: uppercase;
		overflow-wrap: anywhere;
		color: var(--text-h);
	}

	.action-rarity {
		display: inline-flex;
		align-items: center;
		justify-content: center;
		padding: calc(0.2rem + var(--pc-width, 2px)) calc(0.35rem + var(--pc-width, 2px));
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 0.7rem;
		/* INFO: Pypx ink is taller than its 1em line box, so the vertical
		   padding starts inside the pixel-bordered fill inset (--pc-width). */
		line-height: 1;
		letter-spacing: 0.06em;
		text-transform: uppercase;
		white-space: nowrap;
		color: var(--blackCard);
		--pc-border: var(--pixel-shadow);
	}

	.action-primary {
		display: inline-flex;
		align-items: center;
		justify-content: center;
		gap: 0.35rem;
		min-width: 44px;
		min-height: 44px;
	}

	@media (prefers-reduced-motion: reduce) {
		.palette-tile {
			transition: none;
		}

		.palette-tile:hover,
		.palette-tile:focus-visible {
			transform: none;
		}
	}
</style>
