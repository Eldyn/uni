<!-- The shop home hero row: the first entry as a large tile, the rest as small
     tiles. An entry is a catalogue item or a rule set (a [RULESET] tile).
     Container queries pick the layout from the row width: wide puts the small
     tiles in a 2x2 grid beside the large one, medium stacks two of them,
     narrow turns every tile into a full-width swipe carousel with dots. All
     tiles stay in the DOM; the arrows only page the small tiles. The carousel
     never moves on its own. -->
<script module lang="ts">
	/* INFO: these widths mirror the @container queries in the style block. */
	export const WIDE_MIN_WIDTH = 720;
	export const MEDIUM_MIN_WIDTH = 480;
</script>

<script lang="ts">
	import RuleSetHero from "$components/shop/RuleSetHero.svelte";
	import ShopHero from "$components/shop/ShopHero.svelte";
	import { shopItemText } from "$components/shop/ItemCard.svelte";
	import type { CatalogueItem, Loadout } from "$lib/avatar/types";
	import type { HeroEntry } from "$lib/shop/shopRows";
	import { storeI18n } from "$stores/i18n.svelte";

	type HeroLayout = "wide" | "medium" | "narrow";

	let {
		entries,
		loadout,
		onselect,
		owned = new Set<string>()
	}: {
		entries: HeroEntry[];
		/** The preview look behind each item tile, shared or picked per item. */
		loadout: Loadout | null | ((item: CatalogueItem) => Loadout | null);
		onselect: (entry: HeroEntry) => void;
		owned?: Set<string>;
	} = $props();

	const SMALLS_PER_PAGE: Record<HeroLayout, number> = { wide: 4, medium: 2, narrow: 4 };

	let row = $state<HTMLElement | null>(null);
	let track = $state<HTMLElement | null>(null);
	let layout = $state<HeroLayout>("wide");
	let page = $state(0);
	let activeSlide = $state(0);

	const locale = $derived(storeI18n.locale);
	const rowLabel = $derived(shopItemText("shop_hero_label", "Featured", locale));
	const previousLabel = $derived(shopItemText("shop_hero_prev", "Previous", locale));
	const nextLabel = $derived(shopItemText("shop_hero_next", "Next", locale));

	const smallCount = $derived(Math.max(entries.length - 1, 0));
	const smallsPerPage = $derived(SMALLS_PER_PAGE[layout]);
	const pageCount = $derived(Math.max(Math.ceil(smallCount / smallsPerPage), 1));
	const lastPage = $derived(pageCount - 1);
	const currentPage = $derived(Math.min(page, lastPage));
	const pageSmallCount = $derived(
		Math.max(Math.min(smallsPerPage, smallCount - currentPage * smallsPerPage), 0)
	);
	const currentSlide = $derived(Math.min(activeSlide, entries.length - 1));
	const isCarousel = $derived(layout === "narrow");

	function slideLabel(index: number): string {
		return shopItemText("shop_hero_dot", `Featured ${index + 1} of ${entries.length}`, locale, {
			index: index + 1,
			count: entries.length
		});
	}

	function loadoutFor(item: CatalogueItem): Loadout | null {
		return typeof loadout === "function" ? loadout(item) : loadout;
	}

	function isOnPage(index: number): boolean {
		if (index === 0) return true;
		return Math.floor((index - 1) / smallsPerPage) === currentPage;
	}

	/** 1-based place of a small tile on its page; 0 for the lead tile. */
	function pagePosition(index: number): number {
		if (index === 0) return 0;
		return ((index - 1) % smallsPerPage) + 1;
	}

	function layoutForWidth(width: number): HeroLayout {
		if (width >= WIDE_MIN_WIDTH) return "wide";
		if (width >= MEDIUM_MIN_WIDTH) return "medium";
		return "narrow";
	}

	$effect(() => {
		if (!row || typeof ResizeObserver === "undefined") return;
		const observer = new ResizeObserver(([entry]) => {
			const nextLayout = layoutForWidth(entry.contentRect.width);
			if (nextLayout === layout) return;
			layout = nextLayout;
			page = 0;
		});
		observer.observe(row);
		return () => observer.disconnect();
	});

	function showPreviousPage(): void {
		page = Math.max(currentPage - 1, 0);
	}

	function showNextPage(): void {
		page = Math.min(currentPage + 1, lastPage);
	}

	function followScroll(): void {
		if (!track || track.clientWidth === 0) return;
		const index = Math.round(track.scrollLeft / track.clientWidth);
		activeSlide = Math.min(Math.max(index, 0), entries.length - 1);
	}

	function prefersReducedMotion(): boolean {
		return window.matchMedia?.("(prefers-reduced-motion: reduce)").matches ?? false;
	}

	function showSlide(index: number): void {
		activeSlide = index;
		track?.scrollTo?.({
			left: index * track.clientWidth,
			behavior: prefersReducedMotion() ? "auto" : "smooth"
		});
	}
</script>

{#if entries.length > 0}
	<section
		class="hero-row"
		bind:this={row}
		aria-roledescription={isCarousel ? "carousel" : undefined}
		aria-label={rowLabel}
		data-page={currentPage}
		data-page-smalls={pageSmallCount}
	>
		<div class="hero-track" bind:this={track} onscroll={followScroll}>
			{#each entries as entry, index (entry.item.id)}
				<div
					class="hero-slot"
					class:hero-lead={index === 0}
					role="group"
					aria-roledescription={isCarousel ? "slide" : undefined}
					aria-label={slideLabel(index)}
					data-on-page={isOnPage(index)}
					data-page-position={pagePosition(index)}
				>
					{#if entry.kind === "rule"}
						<RuleSetHero
							item={entry.item}
							size={index === 0 ? "large" : "small"}
							owned={owned.has(entry.item.id)}
							onselect={() => onselect(entry)}
						/>
					{:else}
						<ShopHero
							item={entry.item}
							size={index === 0 ? "large" : "small"}
							owned={owned.has(entry.item.id)}
							loadout={loadoutFor(entry.item)}
							onselect={() => onselect(entry)}
						/>
					{/if}
				</div>
			{/each}
		</div>

		{#if entries.length > 1}
			<div class="hero-controls">
				{#if pageCount > 1}
					<button
						type="button"
						class="hero-arrow pixel-bordered"
						aria-label={previousLabel}
						aria-disabled={currentPage === 0}
						onclick={showPreviousPage}
					>
						<span aria-hidden="true">&lt;</span>
					</button>
					<button
						type="button"
						class="hero-arrow pixel-bordered"
						aria-label={nextLabel}
						aria-disabled={currentPage === lastPage}
						onclick={showNextPage}
					>
						<span aria-hidden="true">&gt;</span>
					</button>
				{/if}

				<div class="hero-dots">
					{#each entries as entry, index (entry.item.id)}
						<button
							type="button"
							class="hero-dot"
							aria-label={slideLabel(index)}
							aria-current={index === currentSlide ? "true" : undefined}
							onclick={() => showSlide(index)}
						>
							<span class="hero-dot-mark pixel-corners" aria-hidden="true"></span>
						</button>
					{/each}
				</div>
			</div>
		{/if}
	</section>
{/if}

<style>
	.hero-row {
		container-type: inline-size;
		container-name: shop-hero;
		display: flex;
		flex-direction: column;
		gap: 0.5rem;
		min-width: 0;
	}

	/* Narrow by default: a full-width swipe carousel, one tile per view. */
	.hero-track {
		display: flex;
		gap: 0;
		overflow-x: auto;
		overscroll-behavior-x: contain;
		scroll-snap-type: x mandatory;
		scrollbar-width: none;
	}

	.hero-track::-webkit-scrollbar {
		display: none;
	}

	.hero-slot {
		display: flex;
		flex: 0 0 100%;
		min-width: 0;
		min-height: 14rem;
		scroll-snap-align: start;
		scroll-snap-stop: always;
	}

	.hero-slot > :global(:is(.shop-hero, .rule-set-hero)) {
		flex: 1;
	}

	.hero-controls {
		display: flex;
		align-items: center;
		justify-content: center;
		gap: 0.5rem;
	}

	.hero-arrow {
		display: none;
		place-items: center;
		min-width: 44px;
		min-height: 44px;
		padding: 0;
		--pc-border: var(--accent);
		--pc-fill: var(--surface-deep);
		color: var(--accent);
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 1.25rem;
		line-height: 1;
		cursor: pointer;
	}

	.hero-arrow:hover:not([aria-disabled="true"]) {
		--pc-fill: color-mix(in srgb, var(--accent) 18%, var(--surface-deep));
		color: var(--accent-h);
	}

	.hero-arrow:focus-visible {
		outline: 2px solid var(--accent);
		outline-offset: 2px;
	}

	.hero-arrow[aria-disabled="true"] {
		--pc-border: var(--border);
		color: var(--text);
		cursor: default;
		opacity: 0.6;
	}

	.hero-dots {
		display: flex;
		flex-wrap: wrap;
		justify-content: center;
	}

	.hero-dot {
		display: grid;
		place-items: center;
		min-width: 44px;
		min-height: 44px;
		padding: 0;
		border: none;
		background: transparent;
		cursor: pointer;
	}

	.hero-dot-mark {
		width: 12px;
		height: 12px;
		border: 2px solid var(--accent-border);
		background: var(--surface-deep);
	}

	.hero-dot[aria-current="true"] .hero-dot-mark {
		border-color: var(--accent);
		background: var(--accent);
	}

	.hero-dot:focus-visible {
		outline: 2px solid var(--accent);
		outline-offset: -6px;
	}

	@media (prefers-reduced-motion: no-preference) {
		.hero-track {
			scroll-behavior: smooth;
		}
	}

	@media (prefers-reduced-motion: reduce) {
		.hero-track {
			scroll-behavior: auto;
		}
	}

	/* Medium: the large tile beside two stacked small tiles, arrows page them. */
	@container shop-hero (min-width: 480px) {
		.hero-track {
			display: grid;
			grid-template-columns: minmax(0, 2fr) minmax(0, 1fr);
			grid-auto-rows: minmax(6rem, 1fr);
			gap: 0.75rem;
			overflow: visible;
			scroll-snap-type: none;
		}

		.hero-slot {
			min-height: 0;
		}

		.hero-lead {
			grid-row: span 2;
			grid-column: 1;
		}

		.hero-slot.hero-lead:only-child {
			grid-column: 1 / -1;
		}

		.hero-row[data-page-smalls="1"] .hero-slot[data-page-position="1"] {
			grid-row: span 2;
		}

		.hero-slot[data-on-page="false"] {
			display: none;
		}

		.hero-controls {
			justify-content: flex-end;
		}

		.hero-controls:not(:has(.hero-arrow)) {
			display: none;
		}

		.hero-arrow {
			display: grid;
		}

		.hero-dots {
			display: none;
		}
	}

	/* Wide: the large tile beside a 2x2 grid of small tiles. */
	@container shop-hero (min-width: 720px) {
		.hero-track {
			grid-template-columns: minmax(0, 2fr) repeat(2, minmax(0, 1fr));
			gap: 0.5rem;
		}

		/* Fewer than four small tiles stretch to fill the 2x2 block. */
		.hero-row[data-page-smalls="1"] .hero-slot[data-page-position="1"] {
			grid-column: span 2;
		}

		.hero-row[data-page-smalls="2"] .hero-slot:not(.hero-lead) {
			grid-row: span 2;
		}

		.hero-row[data-page-smalls="3"] .hero-slot[data-page-position="3"] {
			grid-column: span 2;
		}
	}
</style>
