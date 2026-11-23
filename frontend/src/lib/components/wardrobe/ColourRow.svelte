<!-- A tint item's colours as region chips, a palette picker, and the swatch
     grid of the selected palette only. A swatch from a paid palette the
     account does not own is locked (dimmed with a diagonal slash); a click
     reports it through `onlocked` instead of picking it, unless `tryable`
     leaves it out: then it is plainly locked and a click does nothing. When
     `skinFirst` is set (a motif) the skin colour is shown as a locked chip,
     so only the later regions are pickable. -->
<script lang="ts">
	import PalettePicker from "$components/wardrobe/PalettePicker.svelte";
	import { defaultPaletteId } from "$lib/avatar/palettes";
	import type { Palette } from "$lib/avatar/types";
	import { swatchName } from "$lib/shop/swatchText";

	let {
		regions,
		colours,
		palettes,
		onpick,
		label,
		regionLabels = [],
		locked = new Set<string>(),
		tryable = undefined,
		lockedLabel = "Locked colour: tap to try it on",
		plainLockedLabel = "Locked colour",
		onlocked = () => {},
		skinFirst = false,
		skinHex = "#000000",
		skinLabel = undefined,
		paletteLabel = "Palettes",
		noneLabel = "None",
		allowReset = true
	}: {
		regions: number;
		colours: string[];
		palettes: Palette[];
		onpick: (region: number, swatchId: string) => void;
		label: string;
		regionLabels?: string[];
		locked?: ReadonlySet<string>;
		/** The locked swatches a click may try on; every locked one if unset. */
		tryable?: ReadonlySet<string>;
		lockedLabel?: string;
		/** Label of a locked swatch that cannot be tried on. */
		plainLockedLabel?: string;
		/** Called with a locked swatch's id and the active region on a click. */
		onlocked?: (swatchId: string, region: number) => void;
		skinFirst?: boolean;
		skinHex?: string;
		/** Visible label of the locked skin row of a motif. */
		skinLabel?: string;
		paletteLabel?: string;
		/** Visible label of the reset swatch that clears a region's colour. */
		noneLabel?: string;
		/** Offer the reset swatch; off for the skin row, which has no default. */
		allowReset?: boolean;
	} = $props();

	const pickable = $derived(skinFirst ? Math.max(0, regions - 1) : regions);

	let activeRegion = $state(0);
	/** The palette the player chose; null follows the active region's color. */
	let chosenPalette = $state<string | null>(null);
	const region = $derived(Math.min(activeRegion, Math.max(0, pickable - 1)));
	const paletteId = $derived(chosenPalette ?? defaultPaletteId(palettes, colours[region], locked));
	const shown = $derived(palettes.find((palette) => palette.id === paletteId)?.swatches ?? []);

	function hexOf(swatchId: string | undefined): string {
		for (const palette of palettes) {
			const swatch = palette.swatches.find((entry) => entry.id === swatchId);
			if (swatch) return swatch.hex;
		}
		return "transparent";
	}

	function canTry(swatchId: string): boolean {
		return tryable?.has(swatchId) ?? true;
	}

	function lockedText(swatchId: string): string {
		return canTry(swatchId) ? lockedLabel : plainLockedLabel;
	}

	function pickSwatch(swatchId: string): void {
		if (!locked.has(swatchId)) onpick(region, swatchId);
		else if (canTry(swatchId)) onlocked(swatchId, region);
	}

	function selectRegion(index: number): void {
		activeRegion = index;
		chosenPalette = null;
	}

	/** The row label for a colour index, skipping the skin region on a motif. */
	function regionLabel(index: number): string {
		const regionIndex = index + (skinFirst ? 1 : 0);
		return regionLabels[regionIndex] ?? `Region ${regionIndex + 1}`;
	}
</script>

<div class="colour-rows" role="group" aria-label={label}>
	<div class="colour-regions">
		{#if skinFirst}
			<span class="colour-region colour-region--skin" data-region="skin">
				<span class="colour-chip" style="--swatch: {skinHex}" aria-hidden="true"></span>
				<span class="colour-row-label font-tiny">{skinLabel ?? regionLabels[0] ?? "Region 1"}</span>
			</span>
		{/if}

		{#each Array.from({ length: pickable }, (_, index) => index) as index (index)}
			<button
				type="button"
				class="colour-region"
				data-region={index}
				aria-pressed={index === region}
				onclick={() => selectRegion(index)}
			>
				<span
					class="colour-chip"
					class:colour-chip--none={colours[index] === "basic:none"}
					style="--swatch: {hexOf(colours[index])}"
					aria-hidden="true"
				></span>
				<span class="colour-row-label font-tiny">{regionLabel(index)}</span>
			</button>
		{/each}
	</div>

	{#if pickable > 0}
		<PalettePicker
			{palettes}
			selected={paletteId}
			{locked}
			label={paletteLabel}
			onselect={(id) => (chosenPalette = id)}
		/>

		<div class="colour-swatches" data-palette={paletteId}>
			{#if allowReset}
				<button
					type="button"
					class="colour-swatch colour-swatch--none"
					data-swatch-id="basic:none"
					data-locked="false"
					aria-pressed={colours[region] === "basic:none"}
					aria-label={noneLabel}
					onclick={() => onpick(region, "basic:none")}
				></button>
			{/if}
			{#each shown as swatch (swatch.id)}
				<button
					type="button"
					class="colour-swatch"
					data-swatch-id={swatch.id}
					data-locked={locked.has(swatch.id) ? "true" : "false"}
					aria-pressed={colours[region] === swatch.id}
					aria-disabled={locked.has(swatch.id) && !canTry(swatch.id) ? "true" : undefined}
					aria-label={locked.has(swatch.id)
						? `${swatchName(swatch.id)}, ${lockedText(swatch.id)}`
						: swatchName(swatch.id)}
					title={locked.has(swatch.id) ? lockedText(swatch.id) : undefined}
					style="--swatch: {swatch.hex}"
					onclick={() => pickSwatch(swatch.id)}
				></button>
			{/each}
		</div>
	{/if}
</div>

<style>
	.colour-rows {
		display: flex;
		flex-direction: column;
		gap: 0.6rem;
		min-width: 0;
	}

	.colour-regions {
		display: flex;
		flex-wrap: wrap;
		gap: 0.35rem;
		min-width: 0;
	}

	.colour-region {
		display: flex;
		align-items: center;
		gap: 0.35rem;
		min-height: 44px;
		padding: 0.2rem 0.5rem;
		border: 2px solid var(--border);
		background: none;
		color: var(--text);
		cursor: pointer;
		clip-path: none;
	}

	.colour-region[aria-pressed="true"] {
		border-color: var(--accent);
	}

	.colour-region--skin {
		border-style: dashed;
		cursor: default;
	}

	.colour-chip {
		width: 14px;
		height: 14px;
		background: var(--swatch);
	}

	.colour-chip--none {
		background: repeating-conic-gradient(var(--surface) 0% 25%, var(--border) 0% 50%) 0 0 / 8px 8px;
	}

	.colour-row-label {
		color: var(--text);
	}

	/* INFO: the swatch grid is its own bounded strip: it wraps and scrolls
	   vertically inside itself, so a long palette never widens the pane. */
	.colour-swatches {
		display: flex;
		flex-wrap: wrap;
		gap: 0.15rem;
		max-height: 6.5rem;
		padding: 0.25rem;
		border: 2px solid var(--border);
		background: var(--surface-deep);
		overflow-x: hidden;
		overflow-y: auto;
		overscroll-behavior: contain;
		scrollbar-width: thin;
	}

	/* INFO: a 44px hit area around a 30px visible colour cell. */
	.colour-swatch {
		position: relative;
		display: block;
		flex: 0 0 auto;
		width: 44px;
		height: 44px;
		padding: 0;
		border: none;
		background: none;
		cursor: pointer;
		/* Swatches are square tiles, so they opt out of the global notch clip. */
		clip-path: none;
	}

	.colour-swatch::before {
		content: "";
		position: absolute;
		inset: 7px;
		border: 2px solid var(--border);
		background: var(--swatch);
		box-sizing: border-box;
	}

	.colour-swatch[aria-pressed="true"]::before {
		border-color: var(--accent);
		box-shadow: 0 0 0 2px var(--accent);
	}

	.colour-swatch--none::before {
		background: repeating-conic-gradient(var(--surface) 0% 25%, var(--border) 0% 50%) 0 0 / 8px 8px;
	}

	.colour-swatch[data-locked="true"] {
		opacity: 0.4;
		cursor: not-allowed;
	}

	/* A diagonal strike marks a paid palette the account does not own. */
	.colour-swatch[data-locked="true"]::before {
		background:
			linear-gradient(
				135deg,
				transparent 45%,
				var(--border) 45%,
				var(--border) 55%,
				transparent 55%
			),
			var(--swatch);
	}

	/* INFO: a phone on its side has little height; keep the swatch strip
	   shorter and let it scroll inside itself. */
	@media (orientation: landscape) and (max-height: 520px) {
		.colour-swatches {
			max-height: 4.5rem;
		}
	}
</style>
