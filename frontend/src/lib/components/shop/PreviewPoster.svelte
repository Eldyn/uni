<!-- The 4:3 frame of a game preview: the still table, or the live layer when
     one is given. The lazy loader and the game preview stage both draw this
     frame, so the stage keeps its size, border and background when the live
     stage takes over from the loader.

     The still is a representative table, never a single art image: the
     previewed playmat or background is the table surface, the previewed card
     back sits on the bots' fans and the draw pile, the previewed card face is
     the local hand of five. Without WebGL, under reduced motion, while the
     board chunk loads or after a lost lease, the GAME tab still reads as a
     table with a hand. -->
<script lang="ts">
	import type { Snippet } from "svelte";
	import type { HTMLAttributes } from "svelte/elements";
	import CardSkinFace from "$components/shop/CardSkinFace.svelte";
	import FullscreenPreview from "$components/shop/FullscreenPreview.svelte";
	import { getItem } from "$lib/avatar/catalogue";
	import { cardBackUrl } from "$lib/cards/skinPaths";
	import type { CardValueFace } from "$lib/cards/skinFaces";
	import type { ItemAsset } from "$lib/avatar/types";
	import type { TableLook } from "$lib/cosmetics/cosmeticView.svelte";
	import { galleryColour } from "$lib/shop/skinGallery";
	import { assetUrl } from "$lib/utils/assetUrl";

	let {
		posterUrl,
		label,
		override = {},
		controls = true,
		element = $bindable(null),
		class: className = "",
		live,
		notice,
		...rest
	}: HTMLAttributes<HTMLDivElement> & {
		/** The still art of a playmat or background item; null for a card one. */
		posterUrl: string | null;
		/** The accessible name of the stage. */
		label: string;
		/** The table slots the preview stands in for. */
		override?: Partial<TableLook>;
		/** The fullscreen control; off only where the frame is decorative. */
		controls?: boolean;
		element?: HTMLElement | null;
		class?: string;
		/** The live layer drawn in place of the still. */
		live?: Snippet;
		/** A message laid over the still, such as a failed load. */
		notice?: Snippet;
	} = $props();

	const NEUTRAL_POSTER = "/assets/playmat.png";
	/** The local hand of the still: five faces, enough to read as a hand. */
	const STILL_HAND: readonly CardValueFace[] = ["7", "3", "skip", "1", "9"];
	/** Card backs on each bot fan and on the draw pile. */
	const BOT_FAN = [0, 1, 2];
	const DRAW_STACK = [0, 1, 2];

	let fullscreen = $state(false);

	/** The table item the preview stands in for, if it is one. */
	const tableItem = $derived("playmat" in override || "background" in override);
	const tableSrc = $derived(
		tableItem ? (posterUrl ?? assetUrl(NEUTRAL_POSTER)) : assetUrl(NEUTRAL_POSTER)
	);
	const faceAsset = $derived.by((): ItemAsset | null => {
		const id = override.card_face;
		if (!id) return null;
		const item = getItem(id);
		return item?.slot === "card_face" ? item.asset : null;
	});
	const backSrc = $derived(cardBackUrl(override.card_back ?? null));
</script>

<div
	{...rest}
	class="preview-frame {className}"
	class:is-fullscreen={fullscreen}
	bind:this={element}
>
	<div class="preview-visual" role="img" aria-label={label}>
		{#if live}
			{@render live()}
		{:else}
			<div class="preview-still" aria-hidden="true">
				<img class="still-table" src={tableSrc} alt="" draggable="false" />
				<span class="still-scrim"></span>

				<div class="still-bot still-bot-a">
					{#each BOT_FAN as slot (slot)}
						<img class="still-back" src={backSrc} alt="" draggable="false" />
					{/each}
				</div>
				<div class="still-bot still-bot-b">
					{#each BOT_FAN as slot (slot)}
						<img class="still-back" src={backSrc} alt="" draggable="false" />
					{/each}
				</div>

				<div class="still-piles">
					<span class="still-draw">
						{#each DRAW_STACK as slot (slot)}
							<img class="still-back" src={backSrc} alt="" draggable="false" />
						{/each}
					</span>
					<span class="still-discard">
						<CardSkinFace asset={faceAsset} face="7" colour="red" scale={1} />
					</span>
				</div>

				<div class="still-hand">
					{#each STILL_HAND as face (face)}
						<span class="still-card">
							<CardSkinFace asset={faceAsset} {face} colour={galleryColour(face)} scale={1} />
						</span>
					{/each}
				</div>
			</div>
		{/if}
	</div>

	{@render notice?.()}

	{#if controls}
		<FullscreenPreview bind:open={fullscreen} {label} />
	{/if}
</div>

<style>
	.preview-frame {
		position: relative;
		width: 100%;
		aspect-ratio: 4 / 3;
		overflow: hidden;
		border: 2px solid var(--border);
		background: var(--table);
		contain: layout paint;
		container-type: inline-size;
	}

	/* INFO: the same frame expands, so a live preview keeps its one canvas
	   and its one lease; the page colour fills the viewport around it. */
	.preview-frame.is-fullscreen {
		position: fixed;
		inset: 0;
		z-index: 200;
		width: 100%;
		height: 100%;
		aspect-ratio: auto;
		border: none;
		background: var(--bg);
	}

	.preview-visual {
		position: absolute;
		inset: 0;
	}

	.preview-still {
		position: absolute;
		inset: 0;
	}

	.still-table {
		position: absolute;
		inset: 0;
		width: 100%;
		height: 100%;
		object-fit: cover;
		image-rendering: pixelated;
		-webkit-user-select: none;
		user-select: none;
	}

	/* INFO: a vignette that keeps the table's own art visible but pushes the
	   centre (piles and hand) forward. */
	.still-scrim {
		position: absolute;
		inset: 0;
		background: radial-gradient(
			circle at 50% 48%,
			transparent 38%,
			color-mix(in srgb, var(--bg) 52%, transparent) 100%
		);
	}

	.still-bot {
		position: absolute;
		top: 4cqi;
		display: flex;
	}

	.still-bot-a {
		left: 14cqi;
		transform: rotate(-6deg);
	}

	.still-bot-b {
		right: 14cqi;
		transform: rotate(6deg);
	}

	.still-back {
		display: block;
		width: 9cqi;
		aspect-ratio: 43 / 60;
		object-fit: contain;
		image-rendering: pixelated;
	}

	.still-back + .still-back {
		margin-inline-start: -4cqi;
	}

	.still-piles {
		position: absolute;
		top: 15cqi;
		left: 50%;
		display: flex;
		align-items: center;
		gap: 4cqi;
		transform: translateX(-50%);
	}

	.still-draw {
		display: flex;
	}

	.still-draw .still-back {
		width: 11cqi;
	}

	.still-draw .still-back + .still-back {
		margin-inline-start: -8cqi;
	}

	.still-discard {
		display: block;
		width: 11cqi;
		aspect-ratio: 43 / 60;
		transform: rotate(8deg);
	}

	.still-hand {
		position: absolute;
		bottom: 2cqi;
		left: 50%;
		display: flex;
		align-items: flex-end;
		transform: translateX(-50%);
	}

	.still-card {
		display: block;
		width: 16cqi;
		aspect-ratio: 43 / 60;
		transform-origin: 50% 100%;
	}

	/* INFO: CardSkinFace sizes itself in whole pixels; the still is fluid, so
	   its layers fill the wrapper instead. */
	.still-card :global(.skin-face),
	.still-discard :global(.skin-face) {
		width: 100% !important;
		height: 100% !important;
	}

	.still-card + .still-card {
		margin-inline-start: -3.6cqi;
	}

	.still-card:nth-child(1) {
		transform: rotate(-7deg);
	}

	.still-card:nth-child(2) {
		transform: rotate(-3.5deg);
	}

	.still-card:nth-child(4) {
		transform: rotate(3.5deg);
	}

	.still-card:nth-child(5) {
		transform: rotate(7deg);
	}
</style>
