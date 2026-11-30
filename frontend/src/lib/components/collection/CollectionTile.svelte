<!-- One My Collection tile: the item art in a square, then a strip with the
     name and, for an unowned item, the price. An avatar part shows on the
     isolated grey dummy, or worn by the viewer in the Avatar tile mode; a
     table cosmetic or set shows its poster art. A locked secret shows a black
     silhouette and ??? and never loads the real art. Equipped draws a green
     border and a square check, selected an accent border, NEW a small dot, the
     standard item of a slot a Default chip. The whole tile is one button. -->
<script lang="ts">
	import { serverNow } from "$lib/content/serverClock";
	import BlankIcon from "$components/common/BlankIcon.svelte";
	import CardSkinFace from "$components/shop/CardSkinFace.svelte";
	import { itemLabelKey, shopItemText } from "$components/shop/ItemCard.svelte";
	import ItemStage from "$components/shop/ItemStage.svelte";
	import { activeSale, getCatalogue } from "$lib/avatar/catalogue";
	import type { CatalogueItem, Loadout } from "$lib/avatar/types";
	import { cardFaceThumb, cardFaceTileScale } from "$lib/collection/cardFaceThumb";
	import { isLockedSecret, publicItemId } from "$lib/collection/collectionRows";
	import { tilePreviewMode, type TileIconMode } from "$lib/shop/itemView";
	import { rarityTileBackground } from "$lib/shop/rarity";
	import { storeI18n } from "$stores/i18n.svelte";

	let {
		item,
		viewer,
		owned,
		equipped,
		selected,
		isNew,
		nowMs = serverNow(),
		tabStop,
		disabled = false,
		isDefault = false,
		iconMode = "item",
		onselect
	}: {
		item: CatalogueItem;
		/** The viewer's saved look, passed to the stage. */
		viewer: Loadout;
		owned: boolean;
		equipped: boolean;
		selected: boolean;
		isNew: boolean;
		/** The clock for the sale window. */
		nowMs?: number;
		/** In a roving list: true for the one tile Tab reaches, false for the rest. */
		tabStop?: boolean;
		/** True while the slot is blocked, for example by a worn set. */
		disabled?: boolean;
		/** True for the slot's standard item, the look a new account starts with. */
		isDefault?: boolean;
		/** The icon: the item alone (Item) or worn by the viewer (Avatar). */
		iconMode?: TileIconMode;
		onselect: () => void;
	} = $props();

	const locale = $derived(storeI18n.locale);
	const ownedSet = $derived(new Set(owned ? [item.id] : []));
	const lockedSecret = $derived(isLockedSecret(item, ownedSet));
	const domId = $derived(publicItemId(item, ownedSet, getCatalogue()));
	const tileState = $derived(lockedSecret ? "secret" : owned ? "owned" : "locked");
	const stageMode = $derived(tilePreviewMode(item, iconMode));
	const faceThumb = $derived(lockedSecret ? null : cardFaceThumb(item));
	let artWidth = $state(0);
	const faceScale = $derived(cardFaceTileScale(artWidth));

	const name = $derived(
		lockedSecret
			? shopItemText("collection_secret_name", "???", locale)
			: shopItemText(itemLabelKey(item.id), item.name, locale)
	);
	const currencyName = $derived(shopItemText("shop_currency_name", "Blank", locale));
	const defaultLabel = $derived(shopItemText("collection_default", "Default", locale));
	const showPrice = $derived(!owned && !lockedSecret);
	const sale = $derived(showPrice ? activeSale(item, nowMs) : null);
	const currentPrice = $derived(sale?.price ?? item.price);
	const saleText = $derived(sale ? `-${sale.percentOff}%` : "");

	const tileLabel = $derived.by(() => {
		const parts = lockedSecret
			? [shopItemText("collection_tile_secret", "Secret item", locale)]
			: [name];
		if (isDefault) parts.push(defaultLabel);
		if (equipped) parts.push(shopItemText("collection_tile_equipped", "Equipped", locale));
		if (!owned) parts.push(shopItemText("collection_tile_locked", "Locked", locale));
		if (showPrice) {
			parts.push([`${currentPrice} ${currencyName}`, saleText].filter(Boolean).join(" "));
		}
		if (isNew) parts.push(shopItemText("shop_flag_new", "NEW", locale));
		return parts.join(", ");
	});

	function activate(event: KeyboardEvent): void {
		if (event.key !== "Enter") return;
		// Stop the browser's own Enter-to-click so onselect fires exactly once.
		event.preventDefault();
		onselect();
	}
</script>

<button
	type="button"
	class="collection-tile"
	data-item-id={domId}
	data-state={tileState}
	data-selected={selected ? "true" : "false"}
	data-equipped={equipped ? "true" : "false"}
	aria-pressed={selected}
	tabindex={tabStop === undefined ? undefined : tabStop ? 0 : -1}
	aria-label={tileLabel}
	{disabled}
	style="--tile-background: {rarityTileBackground(item.rarity)}"
	onclick={onselect}
	onkeydown={activate}
>
	<span class="tile-art" aria-hidden="true" bind:clientWidth={artWidth}>
		{#if lockedSecret}
			<span class="tile-silhouette">
				<svg viewBox="0 0 16 16" shape-rendering="crispEdges">
					<path d="M5 2h6v1h1v5h-1v1H5V8H4V3h1z M3 10h10v1h1v4H2v-4h1z" />
				</svg>
			</span>
		{:else if faceThumb}
			<span class="tile-face">
				<CardSkinFace
					asset={faceThumb.asset}
					face={faceThumb.face}
					colour={faceThumb.colour}
					scale={faceScale}
				/>
			</span>
		{:else}
			<ItemStage {item} {viewer} {owned} mode={stageMode} decorative />
		{/if}
		{#if equipped}
			<span class="tile-equipped pixel-bordered">✓</span>
		{/if}
		{#if isNew}
			<span class="tile-new-dot"></span>
		{/if}
		{#if isDefault}
			<span class="tile-default pixel-bordered">{defaultLabel}</span>
		{/if}
	</span>
	<span class="tile-strip" aria-hidden="true">
		<span class="tile-name">{name}</span>
		{#if showPrice}
			<span class="tile-price">
				{#if sale}
					<s class="price-old">{item.price}</s>
					<span class="sale-flag pixel-bordered">{saleText}</span>
				{/if}
				<span class="price-current"><BlankIcon />{currentPrice}</span>
			</span>
		{/if}
	</span>
</button>

<style>
	.collection-tile {
		--tile-border: var(--border);

		display: flex;
		flex-direction: column;
		width: 100%;
		min-width: 44px;
		min-height: 44px;
		padding: 0;
		border: 2px solid var(--tile-border);
		background: var(--tile-background);
		color: var(--text);
		cursor: pointer;
		text-align: center;
		/* A tile is a square, so it opts out of the global notch clip. */
		clip-path: none;
		transition:
			transform 0.12s ease,
			filter 0.12s ease;
	}

	.collection-tile[data-equipped="true"] {
		--tile-border: var(--greenCard);
	}

	.collection-tile[data-selected="true"] {
		--tile-border: var(--accent);
	}

	.collection-tile:not(:disabled):hover,
	.collection-tile:focus-visible {
		filter: brightness(1.12);
		transform: translateY(-2px);
	}

	.collection-tile:disabled {
		cursor: not-allowed;
		filter: grayscale(1) brightness(0.7);
	}

	.tile-art {
		position: relative;
		display: block;
		width: 100%;
		aspect-ratio: 1;
		overflow: hidden;
		image-rendering: pixelated;
	}

	.tile-art :global(.item-stage) {
		border: none;
		background-color: transparent;
	}

	/* INFO: a composed face keeps its own 43x60 shape inside the square. */
	.tile-face {
		position: absolute;
		inset: 0;
		display: grid;
		place-items: center;
	}

	.tile-silhouette {
		position: absolute;
		inset: 0;
		display: grid;
		place-items: center;
		filter: brightness(0);
	}

	.tile-silhouette svg {
		width: 62%;
		height: 62%;
		fill: var(--text);
		image-rendering: pixelated;
	}

	.tile-equipped {
		position: absolute;
		top: 0.3rem;
		left: 0.3rem;
		display: grid;
		place-items: center;
		width: 1.5rem;
		height: 1.5rem;
		padding: 0;
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 0.75rem;
		line-height: 1;
		color: var(--blackCard);
		--pc-border: var(--pixel-shadow);
		--pc-fill: var(--greenCard);
	}

	.tile-default {
		position: absolute;
		bottom: 0.3rem;
		left: 0.3rem;
		padding: 2px calc(0.2rem + 2px);
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 0.6rem;
		line-height: 1;
		letter-spacing: 0.04em;
		text-transform: uppercase;
		color: var(--text-h);
		--pc-border: var(--pixel-shadow);
		--pc-fill: var(--surface-deep);
	}

	.tile-new-dot {
		position: absolute;
		top: 0.35rem;
		right: 0.35rem;
		width: 8px;
		height: 8px;
		background: var(--greenCard);
		box-shadow: 0 0 0 2px var(--pixel-shadow);
	}

	.tile-strip {
		display: flex;
		flex-direction: column;
		align-items: center;
		gap: 0.15rem;
		padding: 0.25rem 0.3rem 0.3rem;
		background: color-mix(in srgb, var(--surface-deep) 86%, transparent);
	}

	.tile-name {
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

	.tile-price,
	.price-current {
		display: flex;
		align-items: center;
		gap: 0.25rem;
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 0.75rem;
		color: var(--accent);
	}

	.price-old {
		color: var(--text);
		text-decoration: line-through;
		text-decoration-thickness: 2px;
	}

	.sale-flag {
		padding: 2px calc(0.2rem + 2px);
		font-size: 0.65rem;
		line-height: 1;
		color: var(--on-card-fill);
		--pc-border: var(--pixel-shadow);
		--pc-fill: var(--redCard);
	}

	@media (prefers-reduced-motion: reduce) {
		.collection-tile {
			transition: none;
		}

		.collection-tile:hover,
		.collection-tile:focus-visible {
			transform: none;
		}
	}
</style>
