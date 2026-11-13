<!-- The art view of a card_face skin: one large card and, under it, a row of
     every face the skin defines (numbers, actions, wilds). The row is a radio
     group: a click, a tap or the arrow keys pick the face the large card
     shows. A short stage lists the faces as text chips, so the large card
     stays legible. The gallery fills the 4:3 item stage, so picking a face or
     opening a skin with fewer faces never moves the layout. -->
<script lang="ts">
	import { shopItemText } from "$components/shop/ItemCard.svelte";
	import CardSkinFace from "$components/shop/CardSkinFace.svelte";
	import type { CatalogueItem } from "$lib/avatar/types";
	import type { CardValueFace } from "$lib/cards/skinFaces";
	import {
		cardFaceScale,
		galleryColour,
		galleryFaces,
		galleryLabel,
		galleryRowStyle,
		initialGalleryFace,
		thumbScale
	} from "$lib/shop/skinGallery";
	import { storeI18n } from "$stores/i18n.svelte";

	let { item, itemName }: { item: CatalogueItem; itemName: string } = $props();

	const FACE_STEP: Record<string, number> = {
		ArrowRight: 1,
		ArrowDown: 1,
		ArrowLeft: -1,
		ArrowUp: -1
	};

	let galleryHeight = $state(0);
	let mainWidth = $state(0);
	let mainHeight = $state(0);
	let chosenFace = $state<CardValueFace | null>(null);
	let faceButtons = $state<HTMLButtonElement[]>([]);
	let faceRow = $state<HTMLDivElement | null>(null);

	const locale = $derived(storeI18n.locale);
	const faces = $derived(galleryFaces(item.asset));
	const selected = $derived(
		chosenFace && faces.includes(chosenFace) ? chosenFace : initialGalleryFace(faces)
	);
	const mainScale = $derived(cardFaceScale(mainWidth, mainHeight));
	const smallScale = $derived(thumbScale(galleryHeight));
	const rowStyle = $derived(galleryRowStyle(galleryHeight));
	const groupLabel = $derived(shopItemText("shop_skin_faces", "Card faces", locale));
	const selectedLabel = $derived(faceLabel(selected));

	function faceLabel(face: CardValueFace): string {
		const label = galleryLabel(face);
		return label.key ? shopItemText(label.key, label.fallback, locale) : label.fallback;
	}

	function pick(index: number): void {
		chosenFace = faces[index];
		faceButtons[index]?.focus({ preventScroll: true });
	}

	/** Centres the picked face in the row; the page itself never scrolls. */
	$effect(() => {
		const button = faceButtons[faces.indexOf(selected)];
		if (!faceRow || !button) return;
		const centred = button.offsetLeft - (faceRow.clientWidth - button.offsetWidth) / 2;
		faceRow.scrollTo?.({ left: Math.max(0, centred), behavior: "instant" });
	});

	function moveFace(event: KeyboardEvent, index: number): void {
		let next: number;
		if (event.key === "Home") next = 0;
		else if (event.key === "End") next = faces.length - 1;
		else if (event.key in FACE_STEP) {
			next = (index + FACE_STEP[event.key] + faces.length) % faces.length;
		} else return;

		event.preventDefault();
		pick(next);
	}
</script>

<div class="skin-gallery" bind:clientHeight={galleryHeight}>
	<div
		class="gallery-main"
		role="img"
		aria-label="{itemName}, {selectedLabel}"
		bind:clientWidth={mainWidth}
		bind:clientHeight={mainHeight}
	>
		<CardSkinFace
			asset={item.asset}
			face={selected}
			colour={galleryColour(selected)}
			scale={mainScale}
		/>
	</div>

	{#if faces.length > 1}
		<div
			class="gallery-row"
			data-style={rowStyle}
			role="radiogroup"
			aria-label={groupLabel}
			bind:this={faceRow}
		>
			{#each faces as face, index (face)}
				<button
					type="button"
					class="gallery-face"
					role="radio"
					aria-checked={face === selected}
					aria-label={faceLabel(face)}
					tabindex={face === selected ? 0 : -1}
					bind:this={faceButtons[index]}
					onclick={() => pick(index)}
					onkeydown={(event) => moveFace(event, index)}
				>
					{#if rowStyle === "cards"}
						<CardSkinFace
							asset={item.asset}
							{face}
							colour={galleryColour(face)}
							scale={smallScale}
						/>
					{/if}
					<span class="face-label" aria-hidden="true">{faceLabel(face)}</span>
				</button>
			{/each}
		</div>
	{/if}
</div>

<style>
	.skin-gallery {
		position: absolute;
		inset: 0;
		display: flex;
		flex-direction: column;
		gap: 0.25rem;
		padding: 0.25rem 0;
		box-sizing: border-box;
	}

	.gallery-main {
		display: grid;
		flex: 1 1 0;
		place-items: center;
		min-height: 0;
		overflow: hidden;
	}

	/* INFO: positioned, so a face's offsetLeft is measured from the row. */
	.gallery-row {
		position: relative;
		display: flex;
		flex: none;
		gap: 0.25rem;
		padding: 0.25rem 0.5rem;
		overflow-x: auto;
		overflow-y: hidden;
		overscroll-behavior-x: contain;
		scroll-snap-type: x proximity;
		scrollbar-width: thin;
	}

	.gallery-face {
		display: flex;
		flex: none;
		flex-direction: column;
		align-items: center;
		gap: 0.2rem;
		min-width: 44px;
		min-height: 44px;
		padding: 0.25rem;
		border: none;
		background: transparent;
		color: var(--text);
		cursor: pointer;
		scroll-snap-align: center;
		transition: background-color 0.12s ease;
	}

	/* INFO: a short stage needs every pixel for the large card; the chips
	   are cut at the row edge, which shows that the row scrolls. */
	.gallery-row[data-style="chips"] {
		padding-block: 0;
		scrollbar-width: none;
	}

	.gallery-row[data-style="chips"]::-webkit-scrollbar {
		display: none;
	}

	.gallery-row[data-style="chips"] .gallery-face {
		justify-content: center;
		padding: 0.25rem 0.6rem;
	}

	.gallery-face[aria-checked="true"] {
		background: var(--accent);
		color: var(--bg);
	}

	.gallery-face:hover:not([aria-checked="true"]) {
		color: var(--accent);
	}

	/* INFO: two rings in text and page colour stay visible on the accent fill
	   of the checked face and on the dark stage, as in the mode toggle. */
	.gallery-face:focus-visible {
		box-shadow:
			inset 0 0 0 2px var(--text-h),
			inset 0 0 0 4px var(--bg);
	}

	.face-label {
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 0.7rem;
		line-height: 1;
		white-space: nowrap;
		text-transform: uppercase;
	}

	@media (prefers-reduced-motion: reduce) {
		.gallery-face {
			transition: none;
		}

		.gallery-row {
			scroll-behavior: auto;
		}
	}
</style>
