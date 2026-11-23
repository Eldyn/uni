<!-- The built-in Default tile of one table slot: the standard art the game
     shows when the slot is empty, the name "Default" and the slot name. It
     is always owned and never has a price. It draws like a CollectionTile:
     a card face composes the base deck with its border, a board draws its
     felt full bleed, a background the flat table, and a card back the base
     art. Equipped is a green border and a check, selected an accent border. -->
<script lang="ts">
	import CardSkinFace from "$components/shop/CardSkinFace.svelte";
	import { shopItemText } from "$components/shop/ItemCard.svelte";
	import type { CosmeticSlot } from "$lib/avatar/types";
	import { DEFAULT_CARD_FACE, cardFaceTileScale } from "$lib/collection/cardFaceThumb";
	import { defaultArtUrl, defaultEntryId } from "$lib/collection/defaultEntries";
	import {
		PLAYMAT_POSTER_SHIFT,
		PLAYMAT_POSTER_WIDTH
	} from "$lib/components/game/three/playmatSrc";
	import { storeI18n } from "$stores/i18n.svelte";

	let {
		slot,
		equipped,
		selected,
		tabStop,
		onselect
	}: {
		slot: CosmeticSlot;
		equipped: boolean;
		selected: boolean;
		/** In a roving list: true for the one tile Tab reaches, false for the rest. */
		tabStop?: boolean;
		onselect: () => void;
	} = $props();

	const SLOT_NAME_FALLBACK: Record<CosmeticSlot, string> = {
		card_face: "Card face",
		card_back: "Card back",
		playmat: "Board",
		background: "Background"
	};

	const locale = $derived(storeI18n.locale);
	const artUrl = $derived(defaultArtUrl(slot));
	let artWidth = $state(0);
	const faceScale = $derived(cardFaceTileScale(artWidth));
	const name = $derived(shopItemText("collection_default", "Default", locale));
	const slotName = $derived(
		shopItemText(`collection_slot_${slot}`, SLOT_NAME_FALLBACK[slot], locale)
	);
	const tileLabel = $derived(
		[
			`${name}, ${slotName}`,
			equipped ? shopItemText("collection_tile_equipped", "Equipped", locale) : ""
		]
			.filter(Boolean)
			.join(", ")
	);

	function activate(event: KeyboardEvent): void {
		if (event.key !== "Enter") return;
		// Stop the browser's own Enter-to-click so onselect fires exactly once.
		event.preventDefault();
		onselect();
	}
</script>

<button
	type="button"
	class="default-tile"
	data-item-id={defaultEntryId(slot)}
	data-state="owned"
	data-selected={selected ? "true" : "false"}
	data-equipped={equipped ? "true" : "false"}
	aria-pressed={selected}
	tabindex={tabStop === undefined ? undefined : tabStop ? 0 : -1}
	aria-label={tileLabel}
	onclick={onselect}
	onkeydown={activate}
>
	<span class="tile-art" aria-hidden="true" bind:clientWidth={artWidth}>
		{#if slot === "card_face"}
			<span class="tile-face">
				<CardSkinFace
					asset={null}
					face={DEFAULT_CARD_FACE.face}
					colour={DEFAULT_CARD_FACE.colour}
					scale={faceScale}
				/>
			</span>
		{:else if artUrl}
			<img
				class="default-art"
				class:default-board={slot === "playmat"}
				src={artUrl}
				alt=""
				draggable="false"
				style:--mat-poster-width={slot === "playmat" ? PLAYMAT_POSTER_WIDTH : null}
				style:--mat-poster-shift={slot === "playmat" ? PLAYMAT_POSTER_SHIFT : null}
			/>
		{:else}
			<span class="default-flat" data-slot={slot}></span>
		{/if}
		{#if equipped}
			<span class="tile-equipped pixel-bordered">✓</span>
		{/if}
	</span>
	<span class="tile-strip" aria-hidden="true">
		<span class="tile-name">{name}</span>
		<span class="tile-slot">{slotName}</span>
	</span>
</button>

<style>
	.default-tile {
		--tile-border: var(--border);

		display: flex;
		flex-direction: column;
		width: 100%;
		min-width: 44px;
		min-height: 44px;
		padding: 0;
		border: 2px dashed var(--tile-border);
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

	.default-tile[data-equipped="true"] {
		--tile-border: var(--greenCard);
		border-style: solid;
	}

	.default-tile[data-selected="true"] {
		--tile-border: var(--accent);
		border-style: solid;
	}

	.default-tile:hover,
	.default-tile:focus-visible {
		filter: brightness(1.12);
		transform: translateY(-2px);
	}

	.tile-art {
		position: relative;
		display: grid;
		place-items: center;
		width: 100%;
		aspect-ratio: 1;
		overflow: hidden;
		image-rendering: pixelated;
	}

	/* INFO: a composed face keeps its own 43x60 shape inside the square. */
	.tile-face {
		position: absolute;
		inset: 0;
		display: grid;
		place-items: center;
	}

	.default-art {
		width: 100%;
		height: 100%;
		object-fit: contain;
		padding: 12%;
		/* INFO: the base card back is white, so it needs the dark table
		   behind it to stay visible on a light tile. */
		background: var(--table);
		image-rendering: pixelated;
	}

	/* INFO: a playmat sheet is mostly transparent; draw it at the felt's own
	   share of the sheet so the board fills the tile, not the empty margin. */
	.default-board {
		position: absolute;
		inset: auto;
		top: 50%;
		left: 50%;
		width: var(--mat-poster-width);
		height: auto;
		padding: 0;
		background: none;
		transform: translate(calc(-50% + var(--mat-poster-shift)), -50%);
	}

	/* INFO: the default background is the flat game table, not an image, so
	   draw that table as a full-bleed, lightly textured swatch. */
	.default-flat {
		position: absolute;
		inset: 0;
		background-color: var(--table);
		background-image: radial-gradient(
			color-mix(in srgb, var(--table-text) 12%, transparent) 1px,
			transparent 1px
		);
		background-size: 8px 8px;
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

	.tile-strip {
		display: flex;
		flex-direction: column;
		align-items: center;
		gap: 0.15rem;
		padding: 0.25rem 0.3rem 0.3rem;
		background: color-mix(in srgb, var(--surface-deep) 86%, transparent);
	}

	.tile-name,
	.tile-slot {
		max-width: 100%;
		overflow: hidden;
		text-overflow: ellipsis;
		white-space: nowrap;
	}

	.tile-name {
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 0.75rem;
		line-height: 1.15;
		letter-spacing: 0.04em;
		text-transform: uppercase;
		color: var(--text-h);
	}

	.tile-slot {
		font-family: var(--tiny);
		font-size: 0.7rem;
		color: var(--text);
	}

	@media (prefers-reduced-motion: reduce) {
		.default-tile {
			transition: none;
		}

		.default-tile:hover,
		.default-tile:focus-visible {
			transform: none;
		}
	}
</style>
