<!-- One marketplace card: the art in a square tile (a table cosmetic's own
     art, else the item on the avatar), then the bottom strip with
     the name centred on its own line above a row of wishlist count left and
     price right. A type plate sits bottom-left on the art and a NEW flag
     top-right. The whole card opens the purchase modal; the wishlist toggle is
     a separate control in the corner that never opens it. -->
<script lang="ts">
	import { serverNow } from "$lib/content/serverClock";
	import AvatarFit from "$components/common/AvatarFit.svelte";
	import BlankIcon from "$components/common/BlankIcon.svelte";
	import CardSkinFace from "$components/shop/CardSkinFace.svelte";
	import RarityFrame from "$components/shop/RarityFrame.svelte";
	import { itemLabelKey, shopItemText } from "$components/shop/ItemCard.svelte";
	import { activeSale, isNew } from "$lib/avatar/catalogue";
	import { cosmeticArtUrl } from "$lib/avatar/cosmeticArt";
	import { cardBackUrl, tableArtUrl } from "$lib/cards/skinPaths";
	import { cardFaceThumb, cardFaceTileBox } from "$lib/collection/cardFaceThumb";
	import { itemPreviewLoadout } from "$lib/avatar/previewLoadout";
	import { cardFaceFitScale } from "$lib/shop/skinGallery";
	import { SHOP_TYPE_META, shopTypeOf } from "$lib/shop/itemTypes";
	import type { CatalogueItem, Loadout } from "$lib/avatar/types";
	import { storeI18n } from "$stores/i18n.svelte";

	let {
		item,
		owned,
		selected,
		loadout,
		wishlisted = false,
		wishlistCount = 0,
		showWishlist = true,
		nowMs = serverNow(),
		showTypePlate = true,
		onselect,
		ontoggle
	}: {
		item: CatalogueItem;
		owned: boolean;
		selected: boolean;
		/** The viewer's saved look: its shape and skin dress the preview. */
		loadout: Loadout;
		wishlisted?: boolean;
		wishlistCount?: number;
		/** False for guests: the count is hidden and the toggle is not rendered. */
		showWishlist?: boolean;
		/** The clock for the NEW flag and the sale window. */
		nowMs?: number;
		showTypePlate?: boolean;
		onselect: () => void;
		ontoggle: () => void;
	} = $props();

	const locale = $derived(storeI18n.locale);
	const currencyName = $derived(shopItemText("shop_currency_name", "Blank", locale));
	const name = $derived(shopItemText(itemLabelKey(item.id), item.id, locale));
	const ownedLabel = $derived(shopItemText("shop_owned", "OWNED", locale));
	const addLabel = $derived(shopItemText("shop_wishlist_add", "Add to wishlist", locale));
	const removeLabel = $derived(
		shopItemText("shop_wishlist_remove", "Remove from wishlist", locale)
	);
	const preview = $derived(itemPreviewLoadout(item, loadout, owned));
	/** A card face shows composed, so its border layer is part of the art. */
	const faceThumb = $derived(cardFaceThumb(item));
	/** A table cosmetic shows its own art; an avatar item shows on the avatar. */
	const artUrl = $derived(cosmeticArtUrl(item));
	/** A backdrop or playmat is the whole square, not a picture inside it. */
	const fullBleedArt = $derived(item.slot === "background" || item.slot === "playmat");
	/** A face or back is one 43:60 card, so it fits above the footer. */
	const isCardArt = $derived(item.slot === "card_face" || item.slot === "card_back");
	/** The back's own PNG, else the base back: either way one 43:60 card. */
	const cardBackSrc = $derived(item.slot === "card_back" ? backArtUrl(item) : null);
	const cardSrc = $derived(cardBackSrc ?? artUrl);
	let artWidth = $state(0);
	let artHeight = $state(0);
	let footerHeight = $state(0);
	// INFO: fit the card into the art above the footer, on both axes, so its
	// bottom edge never hides under the strip.
	const cardScale = $derived(cardFaceFitScale(artWidth, Math.max(0, artHeight - footerHeight)));
	const cardBox = $derived(cardFaceTileBox(cardScale));
	const shopType = $derived(shopTypeOf(item));
	const typeMeta = $derived(SHOP_TYPE_META[shopType]);
	const typeLabel = $derived(shopItemText(typeMeta.labelKey, typeMeta.fallback, locale));
	const newLabel = $derived(shopItemText("shop_flag_new", "NEW", locale));
	const flaggedNew = $derived(!owned && isNew(item, nowMs));
	const sale = $derived(owned ? null : activeSale(item, nowMs));
	const currentPrice = $derived(sale?.price ?? item.price);
	const saleText = $derived(sale ? `-${sale.percentOff}%` : "");
	const priceSummary = $derived(
		owned ? ownedLabel : [`${currentPrice} ${currencyName}`, saleText].filter(Boolean).join(" ")
	);
	const openLabel = $derived(
		[name, typeLabel, flaggedNew ? newLabel : "", priceSummary].filter(Boolean).join(", ")
	);

	/** A card back's art URL: the item's own PNG, else the base back. */
	function backArtUrl(cardBack: CatalogueItem): string {
		return cardBack.asset.path === "" ? cardBackUrl(null) : tableArtUrl(cardBack.asset.path);
	}

	function activate(event: KeyboardEvent): void {
		if (event.key !== "Enter") return;
		// Stop the browser's own Enter-to-click so onselect fires exactly once.
		event.preventDefault();
		onselect();
	}

	function toggleWishlist(event: MouseEvent): void {
		// The toggle sits inside the card; the card must stay closed.
		event.stopPropagation();
		ontoggle();
	}
</script>

<article class="marketplace-card" data-marketplace-id={item.id}>
	<button
		type="button"
		class="marketplace-card-open"
		data-item-id={item.id}
		data-selected={selected ? "true" : "false"}
		tabindex={selected ? 0 : -1}
		aria-label={openLabel}
		onclick={onselect}
		onkeydown={activate}
	>
		<RarityFrame rarity={item.rarity}>
			<span class="marketplace-art-tile" bind:clientWidth={artWidth} bind:clientHeight={artHeight}>
				<span class="marketplace-art" aria-hidden="true">
					{#if isCardArt}
						<span class="marketplace-card-art" style="--card-footer: {footerHeight}px">
							{#if faceThumb}
								<CardSkinFace
									asset={faceThumb.asset}
									face={faceThumb.face}
									colour={faceThumb.colour}
									scale={cardScale}
								/>
							{:else if cardSrc}
								<img
									class="marketplace-card-art-image"
									src={cardSrc}
									style="width: {cardBox.width}px; height: {cardBox.height}px"
									alt=""
									draggable="false"
								/>
							{/if}
						</span>
					{:else if artUrl}
						<img
							class="marketplace-art-image"
							class:full-bleed-art={fullBleedArt}
							src={artUrl}
							alt=""
							draggable="false"
						/>
					{:else}
						<AvatarFit loadout={preview} />
					{/if}
				</span>
			</span>
			{#if flaggedNew}
				<span class="new-flag pixel-bordered" class:beside-toggle={showWishlist} aria-hidden="true"
					>{newLabel}</span
				>
			{/if}
			<span class="marketplace-footer" bind:clientHeight={footerHeight}>
				<span class="marketplace-name">{name}</span>
				<span class="marketplace-meta">
					{#if owned}
						<span class="marketplace-owned">{ownedLabel}</span>
					{:else}
						<span class="marketplace-price">
							{#if sale}
								<span class="price-sale-line">
									<s class="price-old">{item.price}</s>
									<span class="sale-flag pixel-bordered">{saleText}</span>
								</span>
							{/if}
							<span class="price-current"><BlankIcon label={currencyName} />{currentPrice}</span>
						</span>
					{/if}
					{#if showWishlist}
						<span class="marketplace-wishlist-count" data-wishlist-count={wishlistCount}>
							<svg class="marketplace-bookmark" viewBox="0 0 10 10" aria-hidden="true">
								<path d="M2 1h6v8L5 6.5 2 9z" />
							</svg>
							{wishlistCount}
						</span>
					{/if}
				</span>
				{#if showTypePlate}
					<span
						class="type-plate pixel-bordered"
						data-type={shopType}
						style="--type-colour: {typeMeta.color}"
						aria-hidden="true"
					>
						<span class="type-glyph pixelart-icons-font-{typeMeta.glyph}"></span>
						<span class="type-plate-label">{typeLabel}</span>
					</span>
				{/if}
			</span>
		</RarityFrame>
	</button>

	{#if showWishlist}
		<button
			type="button"
			class="marketplace-wishlist-toggle"
			data-wishlist-toggle
			aria-pressed={wishlisted}
			aria-label={wishlisted ? removeLabel : addLabel}
			onclick={toggleWishlist}
		>
			<span class="marketplace-wishlist-face">
				<svg class="marketplace-bookmark" viewBox="0 0 10 10" aria-hidden="true">
					<path d="M2 1h6v8L5 6.5 2 9z" />
				</svg>
			</span>
		</button>
	{/if}
</article>

<style>
	.marketplace-card {
		position: relative;
		container-type: inline-size;
		container-name: marketplace-card;
		display: flex;
		min-width: 0;
	}

	.marketplace-card-open {
		display: block;
		width: 100%;
		padding: 0;
		border: none;
		background: none;
		color: var(--text);
		cursor: pointer;
		/* A card is a square tile, so it opts out of the global notch clip. */
		clip-path: none;
	}

	.marketplace-card-open :global(.rarity-frame) {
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

	.marketplace-card-open:hover :global(.rarity-frame),
	.marketplace-card-open:focus-visible :global(.rarity-frame) {
		filter: brightness(1.12);
		transform: translateY(-2px);
		box-shadow: 0 0 14px color-mix(in srgb, var(--rarity-colour) 65%, transparent);
	}

	.marketplace-name {
		display: block;
		padding: 0 0 0.15rem;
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

	.marketplace-art-tile {
		display: grid;
		grid-template-columns: minmax(0, 1fr);
		place-items: center;
		width: 100%;
		aspect-ratio: 1;
		overflow: hidden;
		border-radius: 0;
		background: var(--surface);
	}

	.marketplace-art {
		position: relative;
		display: block;
		width: 100%;
		height: 100%;
	}

	/* INFO: a card is 43:60, so it centres in the area the footer leaves free
	   and its bottom edge never hides under the strip. */
	.marketplace-card-art {
		position: absolute;
		inset: 0 0 var(--card-footer, 0px) 0;
		display: grid;
		place-items: center;
	}

	.marketplace-card-art-image {
		display: block;
		object-fit: contain;
		image-rendering: pixelated;
	}

	.marketplace-art-image {
		display: block;
		width: 100%;
		height: 100%;
		padding: 8%;
		box-sizing: border-box;
		object-fit: contain;
		image-rendering: pixelated;
	}

	/* INFO: a backdrop or mat art is the tile itself, so it bleeds edge to
	   edge and keeps no inner frame. */
	.marketplace-art-image.full-bleed-art {
		padding: 0;
		object-fit: cover;
	}

	.marketplace-footer {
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

	.marketplace-meta {
		display: flex;
		flex-direction: row-reverse;
		align-items: flex-end;
		justify-content: space-between;
		gap: 0.4rem;
	}

	.marketplace-wishlist-count {
		display: flex;
		align-items: center;
		gap: 0.25rem;
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 0.75rem;
		color: var(--text);
	}

	.marketplace-bookmark {
		width: 0.75rem;
		height: 0.75rem;
		fill: currentColor;
	}

	.marketplace-price,
	.marketplace-owned {
		display: flex;
		align-items: center;
		gap: 0.3rem;
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 0.85rem;
		color: var(--accent);
	}

	.marketplace-owned {
		letter-spacing: 0.06em;
	}

	.marketplace-price {
		flex-direction: column;
		align-items: flex-end;
		gap: 0.15rem;
	}

	.price-current {
		display: flex;
		align-items: center;
		gap: 0.3rem;
	}

	.price-sale-line {
		display: flex;
		align-items: center;
		gap: 0.3rem;
		font-size: 0.7rem;
	}

	.price-old {
		color: var(--text);
		text-decoration: line-through;
		text-decoration-thickness: 2px;
	}

	.sale-flag,
	.new-flag,
	.type-plate {
		display: inline-flex;
		align-items: center;
		gap: 0.2rem;
		padding: calc(0.1rem + 2px) calc(0.3rem + 2px);
		font-family: var(--pypx);
		font-weight: 800;
		line-height: 1;
		letter-spacing: 0.04em;
		text-transform: uppercase;
		white-space: nowrap;
		--pc-border: var(--pixel-shadow);
	}

	.sale-flag {
		--pc-fill: var(--redCard);
		color: var(--on-card-fill);
	}

	.new-flag {
		position: absolute;
		top: 0.45rem;
		right: 0.45rem;
		z-index: 3;
		font-size: 0.7rem;
		--pc-fill: var(--greenCard);
		color: var(--blackCard);
	}

	.new-flag.beside-toggle {
		right: 2.75rem;
	}

	.type-plate {
		position: absolute;
		bottom: calc(100% + 0.3rem);
		left: 0.35rem;
		font-size: 0.65rem;
		--pc-fill: var(--type-colour);
		color: var(--blackCard);
	}

	.type-plate[data-type="cards"],
	.type-plate[data-type="rules"] {
		color: var(--on-card-fill);
	}

	/* INFO: the compact feed column is 140px wide; below 10rem only the type
	   icon fits without the label spilling over the art. */
	@container marketplace-card (max-width: 10rem) {
		.type-plate-label {
			display: none;
		}
	}

	/* INFO: a 44px hit area around the small visible bookmark box. */
	.marketplace-wishlist-toggle {
		position: absolute;
		top: 0;
		right: 0;
		z-index: 4;
		display: grid;
		place-items: center;
		width: 2.75rem;
		height: 2.75rem;
		padding: 0;
		border: none;
		background: none;
		color: var(--text);
		cursor: pointer;
		clip-path: none;
	}

	.marketplace-wishlist-face {
		display: grid;
		place-items: center;
		width: 1.6rem;
		height: 1.6rem;
		border: 1px solid var(--surface-deep);
		background: color-mix(in srgb, var(--surface) 85%, transparent);
	}

	.marketplace-wishlist-toggle[aria-pressed="true"] {
		color: var(--accent);
	}

	.marketplace-wishlist-toggle[aria-pressed="true"] .marketplace-wishlist-face {
		border-color: var(--accent);
	}

	.marketplace-wishlist-toggle:hover,
	.marketplace-wishlist-toggle:focus-visible {
		color: var(--accent);
	}

	@media (prefers-reduced-motion: reduce) {
		.marketplace-card-open :global(.rarity-frame) {
			transition: none;
		}

		.marketplace-card-open:hover :global(.rarity-frame),
		.marketplace-card-open:focus-visible :global(.rarity-frame) {
			transform: none;
		}
	}
</style>
