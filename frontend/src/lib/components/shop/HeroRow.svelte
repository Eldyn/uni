<!-- The shop home hero row: the first item as a large tile, the rest as small
     tiles. Container queries pick the layout from the row width: wide puts
     the small tiles in a 2x2 grid beside the large one, medium stacks two of
     them, narrow turns every tile into a full-width swipe carousel with dots.
     All tiles stay in the DOM; the arrows only page the small tiles. The
     carousel never moves on its own. -->
<script lang="ts">
	import ShopHero from "$components/shop/ShopHero.svelte";
	import { shopItemText } from "$components/shop/ItemCard.svelte";
	import type { CatalogueItem, Loadout } from "$lib/avatar/types";
	import { storeI18n } from "$stores/i18n.svelte";

	type HeroLayout = "wide" | "medium" | "narrow";

	let {
		items,
		loadout,
		onselect,
		owned = new Set<string>()
	}: {
		items: CatalogueItem[];
		/** The preview look behind each tile, shared or picked per item. */
		loadout: Loadout | null | ((item: CatalogueItem) => Loadout | null);
		onselect: (item: CatalogueItem) => void;
		owned?: Set<string>;
	} = $props();

	/* INFO: these widths mirror the @container queries in the style block. */
	const WIDE_MIN_WIDTH = 720;
	const MEDIUM_MIN_WIDTH = 480;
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

	const smallCount = $derived(Math.max(items.length - 1, 0));
	const smallsPerPage = $derived(SMALLS_PER_PAGE[layout]);
	const pageCount = $derived(Math.max(Math.ceil(smallCount / smallsPerPage), 1));
	const lastPage = $derived(pageCount - 1);
	const currentPage = $derived(Math.min(page, lastPage));

	function slideLabel(index: number): string {
		return shopItemText("shop_hero_dot", "Hero {index} of {count}", locale)
			.replace("{index}", String(index + 1))
			.replace("{count}", String(items.length));
	}

	function loadoutFor(item: CatalogueItem): Loadout | null {
		return typeof loadout === "function" ? loadout(item) : loadout;
	}

	function isOnPage(index: number): boolean {
		if (index === 0) return true;
		return Math.floor((index - 1) / smallsPerPage) === currentPage;
	}

	function layoutForWidth(width: number): HeroLayout {
		if (width >= WIDE_MIN_WIDTH) return "wide";
		if (width >= MEDIUM_MIN_WIDTH) return "medium";
		return "narrow";
	}

	$effect(() => {
		if (!row || typeof ResizeObserver === "undefined") return;
		const observer = new ResizeObserver(([entry]) => {
			layout = layoutForWidth(entry.contentRect.width);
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
		activeSlide = Math.min(Math.max(index, 0), items.length - 1);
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

{#if items.length > 0}
	<section
		class="hero-row"
		bind:this={row}
		aria-roledescription="carousel"
		aria-label={rowLabel}
		data-page={currentPage}
	>
		<div class="hero-track" bind:this={track} onscroll={followScroll}>
			{#each items as item, index (item.id)}
				<div
					class="hero-slot"
					class:hero-lead={index === 0}
					role="group"
					aria-roledescription="slide"
					aria-label={slideLabel(index)}
					data-on-page={isOnPage(index)}
				>
					<ShopHero
						{item}
						size={index === 0 ? "large" : "small"}
						owned={owned.has(item.id)}
						loadout={loadoutFor(item)}
						onselect={() => onselect(item)}
					/>
				</div>
			{/each}
		</div>

		{#if items.length > 1}
			<div class="hero-controls">
				{#if pageCount > 1}
					<button
						type="button"
						class="hero-arrow pixel-corners"
						aria-label={previousLabel}
						disabled={currentPage === 0}
						onclick={showPreviousPage}
					>
						<span aria-hidden="true">&lt;</span>
					</button>
					<button
						type="button"
						class="hero-arrow pixel-corners"
						aria-label={nextLabel}
						disabled={currentPage === lastPage}
						onclick={showNextPage}
					>
						<span aria-hidden="true">&gt;</span>
					</button>
				{/if}

				<div class="hero-dots">
					{#each items as item, index (item.id)}
						<button
							type="button"
							class="hero-dot"
							aria-label={slideLabel(index)}
							aria-current={index === activeSlide ? "true" : undefined}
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

	.hero-slot > :global(.shop-hero) {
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
		border: 2px solid var(--accent);
		background: var(--surface-deep);
		color: var(--accent);
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 1.25rem;
		line-height: 1;
		cursor: pointer;
	}

	.hero-arrow:hover:not(:disabled) {
		background: var(--accent-bg);
		color: var(--accent-h);
	}

	.hero-arrow:focus-visible {
		outline: 2px solid var(--accent);
		outline-offset: 2px;
	}

	.hero-arrow:disabled {
		border-color: var(--border);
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
			scroll-snap-stop: normal;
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
	}
</style>
