<!-- One card face drawn with a card_face skin, the way a match composes it:
     the background layer, the value layer tinted in the card colour (an
     unpainted wild keeps its own colours) and the tinted border. Each layer
     tries the skin's own art for the face, then the skin folder, then the
     base art. The card is drawn at a whole pixel scale. -->
<script lang="ts">
	import TintedSprite from "$components/common/TintedSprite.svelte";
	import { untrack } from "svelte";
	import type { ItemAsset } from "$lib/avatar/types";
	import { BASE_CARD_FOLDER, type CardValueFace } from "$lib/cards/skinFaces";
	import { skinFaceUrlCandidates } from "$lib/cards/skinPaths";
	import { CARD_FACE_PX, type GalleryColour } from "$lib/shop/skinGallery";

	let {
		asset,
		face,
		colour,
		scale,
		onBaseArt
	}: {
		/** The skin's asset; null draws the base deck. */
		asset: ItemAsset | null;
		face: CardValueFace;
		colour: GalleryColour;
		/** Whole pixels per art pixel. */
		scale: number;
		/** Reports whether the value layer falls back to the base deck art. */
		onBaseArt?: (fromBase: boolean) => void;
	} = $props();

	const CARD_COLOUR_TOKENS: Record<GalleryColour, string> = {
		red: "var(--redCard)",
		yellow: "var(--yellowCard)",
		green: "var(--greenCard)",
		blue: "var(--blueCard)",
		white: "var(--whiteCard)"
	};

	type Layer = "background" | "value" | "border";

	/** Per layer, the candidate URLs that failed to load. */
	let failed = $state<Record<Layer, string[]>>({ background: [], value: [], border: [] });

	const layerNames = $derived<Record<Layer, string>>({
		background: "background",
		value: face,
		border: "border"
	});

	function sourceOf(layer: Layer): string {
		const candidates = skinFaceUrlCandidates(layerNames[layer], asset);
		return candidates.find((url) => !failed[layer].includes(url)) ?? candidates.at(-1)!;
	}

	function markFailed(layer: Layer, url: string): void {
		if (failed[layer].includes(url)) return;
		failed = { ...failed, [layer]: [...failed[layer], url] };
	}

	const backgroundSrc = $derived(sourceOf("background"));
	const valueSrc = $derived(sourceOf("value"));
	const borderSrc = $derived(sourceOf("border"));
	const tintColour = $derived(CARD_COLOUR_TOKENS[colour]);
	const tinted = $derived(face !== "jolly");

	/** The last candidate of a layer is the base deck art. */
	const valueFromBase = $derived(
		asset !== null &&
			asset.path !== BASE_CARD_FOLDER &&
			valueSrc === skinFaceUrlCandidates(face, asset).at(-1)
	);

	$effect(() => {
		const fromBase = valueFromBase;
		untrack(() => onBaseArt?.(fromBase));
	});
</script>

<div
	class="skin-face"
	data-face={face}
	aria-hidden="true"
	style="width: {CARD_FACE_PX.width * scale}px; height: {CARD_FACE_PX.height * scale}px;"
>
	<img
		class="skin-layer"
		src={backgroundSrc}
		alt=""
		draggable="false"
		onerror={() => markFailed("background", backgroundSrc)}
	/>
	{#if tinted}
		<img class="skin-probe" src={valueSrc} alt="" onerror={() => markFailed("value", valueSrc)} />
		<div class="skin-layer">
			<TintedSprite src={valueSrc} color={tintColour} fit="100% 100%" />
		</div>
	{:else}
		<img
			class="skin-layer"
			src={valueSrc}
			alt=""
			draggable="false"
			onerror={() => markFailed("value", valueSrc)}
		/>
	{/if}
	<img class="skin-probe" src={borderSrc} alt="" onerror={() => markFailed("border", borderSrc)} />
	<div class="skin-layer">
		<TintedSprite src={borderSrc} color={tintColour} fit="100% 100%" />
	</div>
</div>

<style>
	.skin-face {
		position: relative;
		flex: none;
		image-rendering: pixelated;
	}

	.skin-layer {
		position: absolute;
		inset: 0;
		width: 100%;
		height: 100%;
		image-rendering: pixelated;
		-webkit-user-select: none;
		user-select: none;
	}

	/* INFO: TintedSprite takes a fixed icon size; here it fills the card, so
	   its inline width and height are overridden. */
	.skin-layer :global(.tinted-sprite) {
		width: 100% !important;
		height: 100% !important;
	}

	.skin-probe {
		display: none;
	}
</style>
