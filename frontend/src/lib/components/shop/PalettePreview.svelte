<!-- A palette shown three ways: its swatch strip; the bare base body that
     steps through the palette's colours once per second (cycle); or a grid of
     the viewer's items in the palette's first colour (samples). The cycle
     stage is frameless; the sample tiles are tiles. A palette with no visible
     colour renders nothing. -->
<script module lang="ts">
	import { getCatalogue } from "$lib/avatar/catalogue";
	import type { CatalogueItem, Loadout, Swatch } from "$lib/avatar/types";

	export type PalettePreviewMode = "strip" | "cycle" | "samples";

	export const CYCLE_STEP_MS = 1000;
	const MIN_SAMPLES = 3;
	const MAX_SAMPLES = 4;
	const NON_AVATAR_SLOTS = new Set(["shape", "card_face", "card_back", "playmat"]);

	/** The swatches a preview shows: no reset sentinel, no hidden swatch. */
	export function visibleSwatches(swatches: readonly Swatch[]): Swatch[] {
		return swatches.filter((swatch) => swatch.pattern !== "none" && swatch.hidden !== true);
	}

	function isSampleable(item: CatalogueItem, shape: string): boolean {
		if (NON_AVATAR_SLOTS.has(item.slot)) return false;
		if (item.regions === 0 || item.tint === "none") return false;
		return !item.shapes || item.shapes.includes(shape);
	}

	function isListed(item: CatalogueItem): boolean {
		return item.hidden !== true && item.unlisted !== true && !item.secret;
	}

	/**
	 * Up to four tintable avatar items: the owned ones first, then starters
	 * of the slots not yet shown, then listed items of those slots.
	 */
	export function sampleItems(owned: ReadonlySet<string>, shape: string): CatalogueItem[] {
		const candidates = getCatalogue().items.filter((item) => isSampleable(item, shape));
		const picked = candidates.filter((item) => owned.has(item.id)).slice(0, MAX_SAMPLES);

		const padding = [
			...candidates.filter((item) => item.starter === true),
			...candidates.filter((item) => item.starter !== true && isListed(item))
		];
		for (const item of padding) {
			if (picked.length >= MIN_SAMPLES) break;
			if (picked.some((entry) => entry.slot === item.slot)) continue;
			picked.push(item);
		}
		return picked;
	}

	/** The base body alone in one swatch, wearing one item in that swatch. */
	export function sampleLoadout(item: CatalogueItem, shape: string, swatchId: string): Loadout {
		// INFO: a motif tints region 1 from the skin, so its list starts at 2.
		const count = item.slot === "motif" ? Math.max(0, item.regions - 1) : item.regions;
		const colours = Array.from({ length: count }, () => swatchId);
		return {
			shape,
			skin: swatchId,
			slots: { [item.slot]: { item: item.id, colours } }
		};
	}
</script>

<script lang="ts">
	import type { ComponentProps } from "svelte";
	import AvatarSprite from "$components/common/AvatarSprite.svelte";
	import { shopItemText } from "$components/shop/ItemCard.svelte";
	import PaletteSwatches from "$components/shop/PaletteSwatches.svelte";
	import { storefrontBase } from "$lib/avatar/previewLoadout";
	import type { Palette } from "$lib/avatar/types";
	import { createBakedAvatar } from "$lib/avatar/useBakedAvatar.svelte";
	import { storeI18n } from "$stores/i18n.svelte";

	type SpriteSize = ComponentProps<typeof AvatarSprite>["size"];

	const SAMPLE_SPRITE_SIZE: SpriteSize = 48;
	const STRIP_CELL_SIZE = 8;

	let {
		palette,
		mode,
		viewer,
		owned,
		size = 96,
		cellSize = STRIP_CELL_SIZE
	}: {
		palette: Palette;
		mode: PalettePreviewMode;
		/** The viewer's saved look: the previews use its storefront body. */
		viewer: Loadout;
		owned: ReadonlySet<string>;
		/** The avatar sprite size of the cycle stage. */
		size?: SpriteSize;
		/** The largest cell of the strip, in px. */
		cellSize?: number;
	} = $props();

	const cycleBaker = createBakedAvatar();
	const sampleBakers = Array.from({ length: MAX_SAMPLES }, () => createBakedAvatar());

	const locale = $derived(storeI18n.locale);
	const previewLabel = $derived(shopItemText("shop_palette_preview", "Palette preview", locale));
	const samplesLabel = $derived(shopItemText("shop_palette_samples", "On your items", locale));

	const swatches = $derived(visibleSwatches(palette.swatches));
	const firstSwatch = $derived(swatches[0]);
	const baseShape = $derived(storefrontBase(viewer).shape);

	let step = $state(0);
	const stepIndex = $derived(swatches.length > 0 ? step % swatches.length : 0);
	const cycleSwatch = $derived(swatches[stepIndex]);

	const samples = $derived(mode === "samples" && firstSwatch ? sampleItems(owned, baseShape) : []);

	// INFO: the cycle runs only while the page is visible and motion is not
	// reduced; a reduced-motion change mid-cycle stops it on the first swatch.
	$effect(() => {
		const swatchCount = swatches.length;
		if (mode !== "cycle" || swatchCount < 2) return;

		const reducedMotion = window.matchMedia?.("(prefers-reduced-motion: reduce)");
		let timer: ReturnType<typeof setInterval> | null = null;
		const start = () => {
			if (reducedMotion?.matches || document.visibilityState === "hidden") return;
			timer ??= setInterval(() => {
				step = (step + 1) % swatchCount;
			}, CYCLE_STEP_MS);
		};
		const stop = () => {
			if (timer !== null) clearInterval(timer);
			timer = null;
		};
		const onVisibilityChange = () => {
			if (document.visibilityState === "hidden") stop();
			else start();
		};
		const onMotionChange = () => {
			if (reducedMotion?.matches) {
				stop();
				step = 0;
			} else start();
		};

		start();
		document.addEventListener("visibilitychange", onVisibilityChange);
		reducedMotion?.addEventListener?.("change", onMotionChange);
		return () => {
			stop();
			document.removeEventListener("visibilitychange", onVisibilityChange);
			reducedMotion?.removeEventListener?.("change", onMotionChange);
		};
	});

	$effect(() => {
		if (mode !== "cycle" || !cycleSwatch) return;
		cycleBaker.set({ shape: baseShape, skin: cycleSwatch.id, slots: {} });
	});

	$effect(() => {
		if (!firstSwatch) return;
		samples.forEach((item, index) => {
			sampleBakers[index].set(sampleLoadout(item, baseShape, firstSwatch.id));
		});
	});

	$effect(() => {
		return () => {
			cycleBaker.destroy();
			for (const baker of sampleBakers) baker.destroy();
		};
	});
</script>

{#if firstSwatch}
	{#if mode === "strip"}
		<div class="palette-strip" data-mode="strip" role="img" aria-label={previewLabel}>
			<PaletteSwatches {swatches} size={cellSize} />
		</div>
	{:else if mode === "cycle"}
		<div
			class="palette-cycle"
			data-mode="cycle"
			data-step={stepIndex}
			role="img"
			aria-label={previewLabel}
		>
			{#if cycleBaker.url}
				<AvatarSprite url={cycleBaker.url} {size} />
			{:else}
				<div class="cycle-placeholder" style="width: {size}px; height: {size}px;"></div>
			{/if}
		</div>
	{:else}
		<div class="palette-samples" data-mode="samples" role="group" aria-label={previewLabel}>
			<span class="samples-caption">{samplesLabel}</span>
			<div class="samples-grid" aria-hidden="true">
				{#each samples as item, index (item.id)}
					{@const url = sampleBakers[index].url}
					<div class="sample-tile" data-item={item.id}>
						{#if url}
							<AvatarSprite {url} size={SAMPLE_SPRITE_SIZE} />
						{:else}
							<div
								class="sample-skeleton"
								style="width: {SAMPLE_SPRITE_SIZE}px; height: {SAMPLE_SPRITE_SIZE}px;"
							></div>
						{/if}
					</div>
				{/each}
			</div>
		</div>
	{/if}
{/if}

<style>
	.palette-strip {
		display: flex;
		width: 100%;
	}

	.palette-cycle {
		display: flex;
		align-items: center;
		justify-content: center;
		image-rendering: pixelated;
	}

	.palette-samples {
		display: flex;
		flex-direction: column;
		gap: 6px;
	}

	.samples-caption {
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 0.75rem;
		letter-spacing: 0.04em;
		color: var(--text);
	}

	.samples-grid {
		display: grid;
		grid-template-columns: repeat(2, max-content);
		gap: 6px;
	}

	.sample-tile {
		display: flex;
		align-items: center;
		justify-content: center;
		padding: 4px;
		border: 2px solid var(--border);
		background: var(--surface-deep);
		image-rendering: pixelated;
	}

	.sample-skeleton {
		background: color-mix(in srgb, var(--surface) 60%, transparent);
	}
</style>
