<!-- The shop search: a modal dialog with a search field, type chips and a
     sort over one results grid. The caller passes the entries the shop may
     list and draws each card; picking a card is the caller's to handle.
     Full screen in the bottom-bar layout, a centred panel on the rail. -->
<script lang="ts">
	import { onMount, tick, type Snippet } from "svelte";
	import Modal from "$components/common/Modal.svelte";
	import { itemLabelKey, shopItemText } from "$components/shop/ItemCard.svelte";
	import { shopSortOptions } from "$components/shop/ShopFilters.svelte";
	import { SHOP_TYPE_META, type ShopType } from "$lib/shop/itemTypes";
	import { rovingFocus } from "$lib/shop/rovingFocus";
	import { searchEntries, type SearchEntry, type ShopSort } from "$lib/shop/shopSearch";

	let {
		entries,
		types,
		popularOrder,
		nowMs,
		locale,
		cardFor,
		onclose
	}: {
		entries: SearchEntry[];
		/** The type chips after All, in shop order. */
		types: ShopType[];
		popularOrder: string[];
		nowMs: number;
		locale: string;
		/** Draws one result; the flag is true for the card that holds the tab stop. */
		cardFor: Snippet<[SearchEntry, boolean]>;
		onclose: () => void;
	} = $props();

	const titleId = $props.id();
	const CHIP_EDGE_TOLERANCE_PX = 1;

	let query = $state("");
	let typeFilter = $state<ShopType | "all">("all");
	let sort = $state<ShopSort>("popular");
	let inputEl: HTMLInputElement | undefined = $state();
	let chipRow: HTMLElement | undefined = $state();
	let chipsHiddenBefore = $state(false);
	let chipsHiddenAfter = $state(false);

	const title = $derived(shopItemText("shop_search_title", "Search the shop", locale));
	const placeholder = $derived(
		shopItemText("shop_search_placeholder", "Search items and rules", locale)
	);
	const closeLabel = $derived(shopItemText("shop_search_close", "Close search", locale));
	const clearLabel = $derived(shopItemText("shop_search_clear", "Clear search", locale));
	const allLabel = $derived(shopItemText("shop_search_type_all", "All", locale));
	const typesLabel = $derived(shopItemText("shop_types_label", "Browse by type", locale));
	const sortLabel = $derived(shopItemText("shop_filter_sort", "Sort", locale));
	const sortOptions = $derived(shopSortOptions(locale));

	function entryName(entry: SearchEntry): string {
		const fallback = entry.kind === "rule" ? entry.item.name : entry.item.id;
		return shopItemText(itemLabelKey(entry.item.id), fallback, locale);
	}

	const results = $derived(
		searchEntries(entries, {
			query,
			type: typeFilter,
			sort,
			popularOrder,
			nowMs,
			nameOf: entryName
		})
	);

	const countLabel = $derived(
		shopItemText("shop_search_results_count", `${results.length} results`, locale, {
			count: results.length
		})
	);
	const emptyLabel = $derived(
		shopItemText("shop_search_empty", `No results for "${query.trim()}"`, locale, {
			query: query.trim()
		})
	);

	let activeIndex = $state(0);
	const tabStop = $derived(Math.min(activeIndex, results.length - 1));
	const resultsKey = $derived(results.map((entry) => entry.item.id).join("\n"));
	$effect(() => {
		void resultsKey;
		activeIndex = 0;
	});

	function clearSearch(): void {
		query = "";
		typeFilter = "all";
		if (chipRow) chipRow.scrollLeft = 0;
		inputEl?.focus();
	}

	function clearQuery(): void {
		query = "";
		inputEl?.focus();
	}

	function prefersReducedMotion(): boolean {
		return window.matchMedia?.("(prefers-reduced-motion: reduce)").matches ?? false;
	}

	function selectType(id: ShopType | "all", chip: HTMLElement): void {
		typeFilter = id;
		chip.scrollIntoView?.({
			block: "nearest",
			inline: "nearest",
			behavior: prefersReducedMotion() ? "auto" : "smooth"
		});
	}

	/** Marks the chip row edges that hide more chips, so CSS can fade them. */
	function chipOverflowCue(row: HTMLElement): () => void {
		const update = (): void => {
			const hiddenAfter = row.scrollWidth - row.clientWidth - row.scrollLeft;
			chipsHiddenBefore = row.scrollLeft > CHIP_EDGE_TOLERANCE_PX;
			chipsHiddenAfter = hiddenAfter > CHIP_EDGE_TOLERANCE_PX;
		};
		update();
		row.addEventListener("scroll", update, { passive: true });
		const resizeObserver =
			typeof ResizeObserver === "undefined" ? null : new ResizeObserver(update);
		resizeObserver?.observe(row);
		return () => {
			row.removeEventListener("scroll", update);
			resizeObserver?.disconnect();
		};
	}

	/**
	 * The on-screen keyboard covers the page without resizing it, and dvh does
	 * not shrink for it, so the panel follows the visual viewport's height.
	 */
	function trackVisualViewport(panel: HTMLElement): () => void {
		const viewport = window.visualViewport;
		if (!viewport) return () => {};
		const update = (): void => {
			panel.style.setProperty("--search-viewport-height", `${viewport.height}px`);
		};
		update();
		viewport.addEventListener("resize", update);
		viewport.addEventListener("scroll", update);
		return () => {
			viewport.removeEventListener("resize", update);
			viewport.removeEventListener("scroll", update);
		};
	}

	async function focusField(): Promise<void> {
		// INFO: the dialog focuses its first control; the field takes over after.
		await tick();
		inputEl?.focus();
	}

	onMount(() => {
		const panel = inputEl?.closest<HTMLElement>('[role="dialog"]');
		const stopTracking = panel ? trackVisualViewport(panel) : () => {};
		void focusField();
		return stopTracking;
	});
</script>

{#snippet typeChip(id: ShopType | "all", label: string, colour: string)}
	<button
		type="button"
		class="search-chip pixel-bordered font-tiny"
		data-search-type={id}
		aria-pressed={typeFilter === id}
		style="--chip-colour: {colour}"
		onclick={(event) => selectType(id, event.currentTarget)}>{label}</button
	>
{/snippet}

<Modal
	open={true}
	{onclose}
	{titleId}
	overlayClass="shop-search-overlay"
	contentClass="shop-search-panel pixel-bordered"
>
	<header class="search-header">
		<h2 class="search-title" id={titleId}>{title}</h2>
		<button type="button" class="search-close" aria-label={closeLabel} onclick={onclose}>
			<span class="pia pixelart-icons-font-close" aria-hidden="true"></span>
		</button>

		<div class="search-field">
			<input
				class="search-input"
				data-search-input
				type="search"
				enterkeyhint="search"
				autocomplete="off"
				aria-label={placeholder}
				{placeholder}
				bind:this={inputEl}
				bind:value={query}
			/>
			{#if query.length > 0}
				<button
					type="button"
					class="search-field-clear"
					data-search-field-clear
					aria-label={clearLabel}
					onclick={clearQuery}
				>
					<span class="pia pixelart-icons-font-close" aria-hidden="true"></span>
				</button>
			{/if}
		</div>

		<div
			class="search-chips"
			role="group"
			aria-label={typesLabel}
			data-overflow-start={chipsHiddenBefore ? "" : undefined}
			data-overflow-end={chipsHiddenAfter ? "" : undefined}
			bind:this={chipRow}
			{@attach chipOverflowCue}
		>
			{@render typeChip("all", allLabel, "var(--accent)")}
			{#each types as type (type)}
				{@const meta = SHOP_TYPE_META[type]}
				{@render typeChip(type, shopItemText(meta.labelKey, meta.fallback, locale), meta.color)}
			{/each}
		</div>

		<label class="search-sort">
			<span class="search-sort-label font-tiny">{sortLabel}</span>
			<select class="search-sort-select font-tiny" data-search-sort bind:value={sort}>
				{#each sortOptions as option (option.value)}
					<option value={option.value}>{option.label}</option>
				{/each}
			</select>
		</label>

		<p class="search-count font-tiny" aria-live="polite" aria-atomic="true">{countLabel}</p>
	</header>

	<div class="search-body">
		{#if results.length > 0}
			<div
				class="search-results"
				data-search-results
				role="list"
				aria-labelledby={titleId}
				{@attach rovingFocus({
					selector: "[data-item-id]",
					grid: true,
					onactive: (index) => (activeIndex = index)
				})}
			>
				{#each results as entry, index (entry.item.id)}
					<div class="search-slot" role="listitem">
						{@render cardFor(entry, index === tabStop)}
					</div>
				{/each}
			</div>
		{:else}
			<div class="search-empty" data-search-empty>
				<p class="search-empty-text">{emptyLabel}</p>
				<button
					type="button"
					class="search-clear btn-secondary"
					data-search-clear
					onclick={clearSearch}>{clearLabel}</button
				>
			</div>
		{/if}
	</div>
</Modal>

<style>
	/* INFO: Modal portals to <body>, so its overlay and panel take global rules. */
	:global(.modal-overlay.shop-search-overlay) {
		padding: var(--space-6);
	}

	:global(.modal-content.shop-search-panel) {
		--pc-fill: var(--bg);
		--pc-border: var(--accent);
		display: flex;
		flex-direction: column;
		gap: var(--space-3);
		width: 100%;
		max-width: 60rem;
		height: 44rem;
		max-height: 100%;
		padding: var(--space-4);
		border: none;
		background: transparent;
		overflow: hidden;
	}

	@media (max-width: 767px) and (min-height: 600px) {
		:global(.modal-overlay.shop-search-overlay) {
			padding: 0;
			align-items: stretch;
		}

		:global(.modal-content.shop-search-panel) {
			--pc-width: 0;
			width: 100%;
			max-width: 100%;
			height: 100%;
			height: var(--search-viewport-height, 100dvh);
			margin: 0;
			padding: var(--space-3);
			box-shadow: none;
		}
	}

	.search-header {
		display: grid;
		flex: none;
		grid-template-columns: auto minmax(0, 1fr);
		grid-template-areas:
			"title title"
			"field field"
			"chips chips"
			"count sort";
		align-items: center;
		gap: var(--space-2) var(--space-3);
	}

	.search-title {
		grid-area: title;
		margin: 0;
		padding-right: 3.75rem;
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 1.1rem;
		letter-spacing: 0.08em;
		text-transform: uppercase;
		color: var(--text-h);
	}

	.search-close {
		grid-area: title;
		justify-self: end;
		display: inline-flex;
		align-items: center;
		justify-content: center;
		min-width: 48px;
		min-height: 48px;
		padding: 0;
		border: 2px solid var(--border);
		background: var(--surface-deep);
		color: var(--text-h);
		font-size: 1.25rem;
		cursor: pointer;
	}

	.search-close:hover {
		border-color: var(--accent);
	}

	.search-field {
		grid-area: field;
		position: relative;
		min-width: 0;
	}

	.search-input {
		width: 100%;
		min-height: 44px;
		padding: var(--space-2) var(--space-12) var(--space-2) var(--space-3);
		border: 2px solid var(--border);
		border-radius: 0;
		background: var(--surface);
		color: var(--text-h);
		font-size: 1rem;
	}

	.search-input::-webkit-search-cancel-button {
		display: none;
		-webkit-appearance: none;
	}

	.search-input:focus-visible {
		outline: 2px solid var(--accent);
		outline-offset: 0;
		border-color: var(--accent);
	}

	.search-field-clear {
		position: absolute;
		top: 0;
		right: 0;
		bottom: 0;
		display: inline-flex;
		align-items: center;
		justify-content: center;
		min-width: 44px;
		min-height: 44px;
		padding: 0;
		border: none;
		background: transparent;
		color: var(--text);
		font-size: 1.25rem;
		cursor: pointer;
	}

	.search-field-clear:hover {
		color: var(--text-h);
	}

	.search-chips {
		--chip-fade-start: 0px;
		--chip-fade-end: 0px;
		grid-area: chips;
		display: flex;
		gap: var(--space-2);
		min-width: 0;
		overflow-x: auto;
		overscroll-behavior-x: contain;
		scroll-snap-type: x proximity;
		scroll-padding-inline: var(--space-8);
		scrollbar-width: none;
		mask-image: linear-gradient(
			to right,
			transparent 0,
			black var(--chip-fade-start),
			black calc(100% - var(--chip-fade-end)),
			transparent 100%
		);
	}

	.search-chips[data-overflow-start] {
		--chip-fade-start: var(--space-8);
	}

	.search-chips[data-overflow-end] {
		--chip-fade-end: var(--space-8);
	}

	.search-chips::-webkit-scrollbar {
		display: none;
	}

	.search-chip {
		display: inline-flex;
		flex: none;
		align-items: center;
		justify-content: center;
		min-height: 44px;
		padding: var(--space-2) calc(var(--space-3) + 2px);
		color: var(--chip-colour);
		font-weight: 800;
		line-height: 1;
		letter-spacing: 0.06em;
		text-transform: uppercase;
		white-space: nowrap;
		cursor: pointer;
		scroll-snap-align: start;
		--pc-border: var(--chip-colour);
		--pc-fill: var(--surface-deep);
	}

	.search-chip:hover {
		--pc-fill: color-mix(in srgb, var(--chip-colour) 18%, var(--surface-deep));
	}

	.search-chip[aria-pressed="true"] {
		--pc-fill: var(--chip-colour);
		color: var(--surface-deep);
	}

	/* INFO: the ring sits inside the notch so the square corners stay clear. */
	.search-chip:focus-visible {
		outline: 2px solid var(--text-h);
		outline-offset: -6px;
	}

	.search-sort {
		grid-area: sort;
		display: flex;
		align-items: center;
		gap: var(--space-2);
		justify-self: end;
		min-width: 0;
	}

	.search-sort-label {
		color: var(--text);
		letter-spacing: 0.06em;
		text-transform: uppercase;
	}

	.search-sort-select {
		min-height: 44px;
		min-width: 0;
		width: 10rem;
		max-width: 100%;
		padding: 0 var(--space-2);
		border: 2px solid var(--border);
		border-radius: 0;
		background: var(--surface);
		color: var(--text-h);
	}

	.search-count {
		grid-area: count;
		margin: 0;
		color: var(--text);
		letter-spacing: 0.06em;
		text-transform: uppercase;
	}

	.search-body {
		flex: 1;
		min-height: 0;
		overflow-y: auto;
		overscroll-behavior: contain;
	}

	.search-results {
		display: grid;
		grid-template-columns: repeat(auto-fill, minmax(140px, 1fr));
		gap: var(--space-3);
		padding: var(--space-1);
	}

	.search-slot {
		display: flex;
		min-width: 0;
	}

	.search-slot > :global(*) {
		flex: 1;
	}

	.search-empty {
		display: flex;
		flex-direction: column;
		align-items: center;
		gap: var(--space-3);
		padding: var(--space-8) var(--space-4);
		text-align: center;
	}

	.search-empty-text {
		margin: 0;
		overflow-wrap: anywhere;
		color: var(--text-h);
	}

	.search-clear {
		min-width: 48px;
		min-height: 48px;
		padding: 0 var(--space-4);
	}

	/* INFO: a short rail viewport (landscape phone) puts the title, field,
	   sort and close on one row and the chips beside the count on the next,
	   so the header stays two rows tall and the results keep the space. */
	@media (max-height: 599px) {
		:global(.modal-overlay.shop-search-overlay) {
			padding: var(--space-2);
		}

		:global(.modal-content.shop-search-panel) {
			gap: var(--space-2);
			padding: var(--space-2) var(--space-3);
		}

		.search-header {
			grid-template-columns: auto minmax(0, 1fr) auto auto;
			grid-template-areas:
				"title field sort close"
				"chips chips count count";
		}

		.search-close {
			grid-area: close;
		}

		.search-title {
			padding-right: 0;
			max-width: 12rem;
			overflow: hidden;
			font-size: 0.85rem;
			white-space: nowrap;
			text-overflow: ellipsis;
		}

		/* INFO: hidden from sight only; it still names the select. */
		.search-sort-label {
			position: absolute;
			width: 1px;
			height: 1px;
			overflow: hidden;
			clip-path: inset(50%);
			white-space: nowrap;
		}

		.search-sort-select {
			width: 8rem;
		}

		.search-count {
			justify-self: end;
			white-space: nowrap;
		}

		.search-results {
			grid-template-columns: repeat(auto-fill, minmax(124px, 1fr));
			gap: var(--space-2);
		}

		.search-empty {
			gap: var(--space-2);
			padding: var(--space-3) var(--space-4);
		}
	}
</style>
