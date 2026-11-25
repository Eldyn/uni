<!-- The item view preview stage: a square (or, for a table cosmetic in the
     item view, 4:3) dark panel that shows one item. An
     avatar part shows alone on a grey dummy, zoomed on its art (isolated),
     or worn on the viewer (on me). A table cosmetic shows its own art and a set
     its hero image (poster); a missing hero image falls back to the avatar.
     A table cosmetic can also show in the game scene (game): a frameless 4:3
     game preview with the item in place of the equipped one. The art of a
     card face skin is a gallery of every face it defines.
     The baked strip is always drawn at whole pixel scales. -->
<script lang="ts">
	import { BOB_LOOP_MS, bobDelayMs } from "$components/common/AvatarSprite.svelte";
	import { itemLabelKey, shopItemText } from "$components/shop/ItemCard.svelte";
	import CardSkinGallery from "$components/shop/CardSkinGallery.svelte";
	import FullscreenPreview from "$components/shop/FullscreenPreview.svelte";
	import LazyGamePreviewStage from "$components/shop/LazyGamePreviewStage.svelte";
	import type { ArtBounds } from "$lib/avatar/artBounds";
	import { loadItemArtBounds } from "$lib/avatar/artBoundsLoader";
	import { getCatalogue } from "$lib/avatar/catalogue";
	import { cosmeticArtUrl } from "$lib/avatar/cosmeticArt";
	import { wholePixelScale } from "$lib/avatar/pixelScale";
	import { itemPreviewLoadout } from "$lib/avatar/previewLoadout";
	import { FRAME_COUNT, FRAME_SIZE } from "$lib/avatar/types";
	import type { CatalogueItem, Loadout } from "$lib/avatar/types";
	import {
		PLAYMAT_POSTER_SHIFT,
		PLAYMAT_POSTER_WIDTH
	} from "$lib/components/game/three/playmatSrc";
	import type { TableLook } from "$lib/cosmetics/cosmeticView.svelte";
	import { createBakedAvatar } from "$lib/avatar/useBakedAvatar.svelte";
	import { assetUrl } from "$lib/utils/assetUrl";
	import {
		isolatedLoadout,
		isolatedPixelScale,
		isolatedViewport,
		WHOLE_FRAME,
		type PreviewMode
	} from "$lib/shop/itemView";
	import { storeI18n } from "$stores/i18n.svelte";

	let {
		item,
		viewer,
		owned,
		mode,
		wide = false,
		decorative = false,
		backdropTitle = null
	}: {
		item: CatalogueItem;
		/** The viewer's saved look: the on-me preview wears the item on it. */
		viewer: Loadout;
		owned: boolean;
		mode: PreviewMode;
		/** A 4:3 stage instead of a square one, in every mode. */
		wide?: boolean;
		/** Drawn inside a control that owns the name: no role, label or clicks. */
		decorative?: boolean;
		/** The item name drawn behind the art. The caller keeps the one
		 *  accessible heading; this layer is decorative. */
		backdropTitle?: string | null;
	} = $props();

	const baked = createBakedAvatar();
	const delayMs = bobDelayMs(Date.now());

	let stageWidth = $state(0);
	/** The item whose hero image failed to load; it falls back to the avatar. */
	let failedId = $state<string | null>(null);

	const locale = $derived(storeI18n.locale);
	const itemName = $derived(shopItemText(itemLabelKey(item.id), item.name, locale));
	const modeName = $derived.by(() => {
		if (mode === "isolated") return shopItemText("shop_view_isolated", "Isolated", locale);
		if (mode === "onme") return shopItemText("shop_view_onme", "On me", locale);
		return null;
	});
	const stageLabel = $derived(modeName ? `${itemName}, ${modeName}` : itemName);
	const gameLabel = $derived(
		shopItemText("shop_preview_game_label", `${itemName}, in game`, locale, { name: itemName })
	);
	const gameOverride = $derived<Partial<TableLook>>({ [item.slot]: item.id });

	const cosmeticArt = $derived(cosmeticArtUrl(item));
	const heroUrl = $derived(assetUrl(`/assets/shop/heroes/${item.id.replaceAll(":", "_")}.png`));
	const posterUrl = $derived.by(() => {
		if (mode !== "poster") return null;
		if (cosmeticArt) return cosmeticArt;
		if (item.slot === "set" && failedId !== item.id) return heroUrl;
		return null;
	});

	/** The art mode of a card face skin draws its gallery, which names itself. */
	const skinGallery = $derived(posterUrl !== null && item.slot === "card_face" && !decorative);
	const unnamedStage = $derived(decorative || mode === "game" || skinGallery);
	/** A tile has no fullscreen control; a real preview stage always has one. */
	const showControls = $derived(!decorative);
	/** The gallery draws its own watermark, so only the plain art gets this one. */
	const artTitle = $derived(skinGallery ? null : backdropTitle);
	/** Large, but scaled down by the stage so it never reaches the controls. */
	const titleSize = $derived(Math.round(Math.min(140, Math.max(22, stageWidth * 0.17))));

	let fullscreen = $state(false);
	let shownMode = $state<PreviewMode | null>(null);

	$effect(() => {
		if (shownMode === mode) return;
		const firstRun = shownMode === null;
		shownMode = mode;
		if (!firstRun) fullscreen = false;
	});

	const isolated = $derived(mode === "isolated" ? isolatedLoadout(item, getCatalogue()) : null);
	const bakeLoadout = $derived.by((): Loadout | null => {
		if (isolated) return isolated;
		if (mode === "game" || posterUrl) return null;
		return itemPreviewLoadout(item, viewer, owned);
	});

	/** The isolated item's art box: undefined while it loads, null when unknown. */
	let artBounds = $state<{ key: string; bounds: ArtBounds | null } | undefined>(undefined);
	const boundsKey = $derived(isolated ? `${item.id}@${isolated.shape}` : null);
	const boundsReady = $derived(boundsKey === null || artBounds?.key === boundsKey);

	$effect(() => {
		const key = boundsKey;
		if (!key || !isolated) return;
		const target = item;
		let current = true;
		loadItemArtBounds(target, isolated.shape).then((bounds) => {
			if (current) artBounds = { key, bounds };
		});
		return () => {
			current = false;
		};
	});

	const viewport = $derived(
		isolated && artBounds?.key === boundsKey
			? isolatedViewport(item, artBounds?.bounds ?? null)
			: WHOLE_FRAME
	);
	const pixel = $derived(
		isolated ? isolatedPixelScale(stageWidth, viewport.span) : wholePixelScale(stageWidth)
	);
	const spriteSize = $derived(FRAME_SIZE * pixel);
	const offsetX = $derived(stageOffset(viewport.centerX));
	const offsetY = $derived(stageOffset(viewport.centerY));

	/**
	 * Puts the viewport centre on the stage centre. A sprite larger than the
	 * stage is kept over every stage edge so no empty band shows.
	 */
	function stageOffset(centre: number): number {
		const centred = Math.round(stageWidth / 2 - centre * pixel);
		if (spriteSize < stageWidth) return centred;
		return Math.min(0, Math.max(stageWidth - spriteSize, centred));
	}

	$effect(() => {
		baked.set(bakeLoadout);
	});

	$effect(() => {
		return () => baked.destroy();
	});
</script>

<div
	class="item-stage"
	class:is-fullscreen={fullscreen}
	data-mode={mode}
	data-wide={wide || mode === "game" ? "true" : undefined}
	data-decorative={decorative ? "true" : undefined}
	aria-hidden={decorative ? "true" : undefined}
	bind:clientWidth={stageWidth}
>
	{#if mode === "game" && !decorative}
		<LazyGamePreviewStage
			override={gameOverride}
			posterUrl={cosmeticArt}
			label={gameLabel}
			controls={showControls}
		/>
	{:else if skinGallery}
		<CardSkinGallery asset={item.asset} {itemName} />
	{:else}
		<div
			class="stage-art"
			role={unnamedStage ? undefined : "img"}
			aria-label={unnamedStage ? undefined : stageLabel}
		>
			{#if artTitle}
				<span class="stage-title" aria-hidden="true" style="font-size: {titleSize}px">
					{artTitle}
				</span>
			{/if}
			{#if posterUrl}
				<img
					class="stage-poster"
					data-slot={item.slot}
					src={posterUrl}
					alt=""
					aria-hidden="true"
					style:--mat-poster-width={item.slot === "playmat" ? PLAYMAT_POSTER_WIDTH : null}
					style:--mat-poster-shift={item.slot === "playmat" ? PLAYMAT_POSTER_SHIFT : null}
					onerror={() => (failedId = item.id)}
				/>
			{:else if baked.url && boundsReady}
				<div
					class="stage-sprite"
					data-scale={pixel}
					aria-hidden="true"
					style="
						--strip-frames: {FRAME_COUNT};
						width: {spriteSize}px;
						height: {spriteSize}px;
						transform: translate({offsetX}px, {offsetY}px);
					"
				>
					<div
						class="stage-sprite-strip"
						style="
							background-image: url('{baked.url}');
							animation-duration: {BOB_LOOP_MS}ms;
							animation-timing-function: steps({FRAME_COUNT});
							animation-delay: {delayMs}ms;
						"
					></div>
				</div>
			{:else}
				<div class="stage-skeleton" aria-hidden="true"></div>
			{/if}
		</div>
		{#if showControls}
			<FullscreenPreview bind:open={fullscreen} label={stageLabel} />
		{/if}
	{/if}
</div>

<style>
	.item-stage {
		--stage-dot: color-mix(in srgb, var(--text) 16%, transparent);

		position: relative;
		width: 100%;
		aspect-ratio: 1;
		overflow: hidden;
		border: 2px solid var(--border);
		background-color: var(--surface-deep);
		background-image: radial-gradient(var(--stage-dot) 1px, transparent 1px);
		background-size: 12px 12px;
		background-position: 6px 6px;
		box-sizing: border-box;
	}

	.item-stage[data-wide="true"] {
		aspect-ratio: 4 / 3;
	}

	.item-stage[data-mode="game"] {
		border: none;
		background: none;
	}

	.item-stage[data-decorative="true"] {
		pointer-events: none;
	}

	/* INFO: the art sits above the name; the name is part of the stage
	   backdrop, only a step brighter than the panel, never a foreground
	   label. The fullscreen control is outside this layer, so it stays on
	   top of both. */
	.stage-art {
		position: absolute;
		inset: 0;
		z-index: 1;
	}

	.stage-title {
		position: absolute;
		inset: 18% 12%;
		z-index: 0;
		display: grid;
		place-items: center;
		overflow: hidden;
		font-family: var(--pypx);
		font-weight: 800;
		line-height: 0.95;
		letter-spacing: 0.02em;
		text-align: center;
		text-wrap: balance;
		overflow-wrap: anywhere;
		color: color-mix(in srgb, var(--backdrop-text) 32%, transparent);
		pointer-events: none;
		user-select: none;
	}

	/* INFO: a full-viewport preview is the same element, so a live game
	   stage keeps one canvas and one lease; the ring of page colour covers
	   the shop behind it. */
	.item-stage.is-fullscreen {
		position: fixed;
		inset: 0;
		z-index: 200;
		margin: auto;
		width: min(100vw, 100vh);
		height: min(100vw, 100vh);
		width: min(100vw, 100dvh);
		height: min(100vw, 100dvh);
		border: none;
		box-shadow: 0 0 0 100vmax var(--bg);
	}

	.item-stage.is-fullscreen[data-wide="true"] {
		width: min(100vw, calc(100vh * 4 / 3));
		height: min(75vw, 100vh);
		width: min(100vw, calc(100dvh * 4 / 3));
		height: min(75vw, 100dvh);
	}

	/* INFO: The box shows one frame; the sheet inside is the full strip and
	   only its own translate moves, so a step re-composites without a repaint. */
	.stage-sprite {
		position: absolute;
		top: 0;
		left: 0;
		z-index: 1;
		overflow: hidden;
		contain: paint;
	}

	.stage-sprite-strip {
		width: calc(var(--strip-frames) * 100%);
		height: 100%;
		background-repeat: no-repeat;
		background-size: 100% 100%;
		image-rendering: pixelated;
		will-change: transform;
		animation-name: stage-bob;
		animation-iteration-count: infinite;
	}

	@keyframes stage-bob {
		from {
			translate: 0 0;
		}
		to {
			translate: -100% 0;
		}
	}

	.stage-poster {
		position: absolute;
		inset: 0;
		z-index: 1;
		width: 100%;
		height: 100%;
		padding: 8%;
		box-sizing: border-box;
		object-fit: contain;
		image-rendering: pixelated;
	}

	/* INFO: a backdrop is the whole table behind the match, so its art fills
	   the stage with no inset. */
	.stage-poster[data-slot="background"] {
		padding: 0;
		object-fit: cover;
	}

	/* INFO: a playmat sheet is mostly transparent; draw it at the felt's own
	   share of the sheet so the board fills the stage, not the empty margin. */
	.stage-poster[data-slot="playmat"] {
		inset: auto;
		top: 50%;
		left: 50%;
		width: var(--mat-poster-width);
		height: auto;
		padding: 0;
		transform: translate(calc(-50% + var(--mat-poster-shift)), -50%);
	}

	.stage-skeleton {
		position: absolute;
		inset: 0;
		z-index: 1;
		background: color-mix(in srgb, var(--surface) 60%, transparent);
	}

	@media (prefers-reduced-motion: reduce) {
		.stage-sprite-strip {
			animation: none !important;
		}
	}
</style>
