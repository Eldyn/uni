<!-- One My Collection section for the table types (cards, board, background)
     and rule sets: a Featured row of unowned picks, an Owned grid and an All
     grid. Each table slot's built-in Default tile leads the Owned grid.
     Each row or grid keeps one tab stop that the arrow keys move. An empty
     Owned grid points to the Shop; a section with no items says it is coming
     soon. Rule sets carry no art, so they draw as read-only rule-set cards
     and have no Featured row. -->
<script lang="ts">
	import { serverNow } from "$lib/content/serverClock";
	import CollectionTile from "$components/collection/CollectionTile.svelte";
	import DefaultTile from "$components/collection/DefaultTile.svelte";
	import { shopItemText } from "$components/shop/ItemCard.svelte";
	import RuleSetCard from "$components/shop/RuleSetCard.svelte";
	import { getCatalogue, isNew as isNewItem } from "$lib/avatar/catalogue";
	import type { CatalogueItem, CosmeticSlot, Loadout } from "$lib/avatar/types";
	import { buildSectionItems, sectionSlots } from "$lib/collection/collectionRows";
	import { defaultEntries, type DefaultEntry } from "$lib/collection/defaultEntries";
	import { rovingFocus } from "$lib/shop/rovingFocus";
	import { getRuleCatalogue, isRuleSetAvailable, type RuleSetItem } from "$lib/shop/rules";
	import { storeI18n } from "$stores/i18n.svelte";
	import { storeNavigation } from "$stores/navigation.svelte";

	type Block = "featured" | "owned" | "all";
	type Entry = CatalogueItem | RuleSetItem | DefaultEntry;

	let {
		section,
		viewer,
		owned,
		equippedIds,
		emptySlots = new Set<CosmeticSlot>(),
		nowMs = serverNow(),
		selectedId = null,
		ontile,
		ondefault,
		onruleset
	}: {
		section: "cards" | "board" | "background" | "rules";
		/** The viewer's saved look, passed to each tile's stage. */
		viewer: Loadout;
		owned: ReadonlySet<string>;
		equippedIds: ReadonlySet<string>;
		/** The slots that show the default look, so their Default tile is equipped. */
		emptySlots?: ReadonlySet<CosmeticSlot>;
		nowMs?: number;
		/** The tile the caller has picked, drawn with the accent border. */
		selectedId?: string | null;
		ontile: (item: CatalogueItem) => void;
		/** Called with the slot of a tapped Default tile. */
		ondefault?: (slot: CosmeticSlot) => void;
		onruleset?: (item: RuleSetItem) => void;
	} = $props();

	const sectionId = $props.id();
	const locale = $derived(storeI18n.locale);

	function isRuleSetOwned(item: RuleSetItem): boolean {
		return owned.has(item.id) || item.starter;
	}

	/** Rule sets the collection lists: owned ones always, others while on sale. */
	function collectionRuleSets(): RuleSetItem[] {
		return getRuleCatalogue()
			.items.filter((item) => {
				if (item.unlisted) return false;
				if (isRuleSetOwned(item)) return true;
				return !item.hidden && isRuleSetAvailable(item, nowMs);
			})
			.sort((a, b) => a.order - b.order);
	}

	const blocks = $derived.by((): Record<Block, Entry[]> => {
		if (section === "rules") {
			const ruleSets = collectionRuleSets();
			return { featured: [], owned: ruleSets.filter(isRuleSetOwned), all: ruleSets };
		}
		const catalogue = getCatalogue();
		const items = buildSectionItems({
			slots: sectionSlots(section),
			catalogue,
			owned,
			featuredIds: catalogue.curation.hero,
			nowMs
		});
		return { ...items, owned: [...defaults, ...items.owned] };
	});
	const defaults = $derived(defaultEntries(section));
	const ownsOnlyDefaults = $derived(blocks.owned.length === defaults.length);

	let activeIndex = $state<Record<Block, number>>({ featured: 0, owned: 0, all: 0 });

	/** A new section starts every tab stop on the first tile. */
	$effect(() => {
		void section;
		activeIndex = { featured: 0, owned: 0, all: 0 };
	});

	function isTabStop(block: Block, index: number): boolean {
		return index === Math.min(activeIndex[block], blocks[block].length - 1);
	}

	function isRuleSet(entry: Entry): entry is RuleSetItem {
		return !("slot" in entry);
	}

	function isDefault(entry: Entry): entry is DefaultEntry {
		return "slot" in entry && !("asset" in entry);
	}

	function isItemOwned(item: CatalogueItem): boolean {
		return owned.has(item.id) || item.starter === true;
	}

	const featuredTitle = $derived(shopItemText("collection_featured", "Featured", locale));
	const ownedTitle = $derived(shopItemText("collection_owned", "Owned", locale));
	const allTitle = $derived(shopItemText("collection_all", "All", locale));
	const emptyOwnedText = $derived(shopItemText("collection_empty_owned", "Nothing yet.", locale));
	const browseShopLabel = $derived(shopItemText("collection_browse_shop", "Browse Shop", locale));
	const comingSoonText = $derived(shopItemText("collection_coming_soon", "Coming soon", locale));
</script>

{#snippet entryCard(entry: Entry, tabStop: boolean)}
	{#if isDefault(entry)}
		<DefaultTile
			slot={entry.slot}
			equipped={emptySlots.has(entry.slot)}
			selected={entry.id === selectedId}
			{tabStop}
			onselect={() => ondefault?.(entry.slot)}
		/>
	{:else if isRuleSet(entry)}
		<RuleSetCard
			item={entry}
			owned={isRuleSetOwned(entry)}
			selected={tabStop}
			onselect={() => onruleset?.(entry)}
		/>
	{:else}
		<CollectionTile
			item={entry}
			{viewer}
			owned={isItemOwned(entry)}
			equipped={equippedIds.has(entry.id)}
			selected={entry.id === selectedId}
			isNew={isNewItem(entry, nowMs)}
			{nowMs}
			{tabStop}
			onselect={() => ontile(entry)}
		/>
	{/if}
{/snippet}

{#snippet entryList(block: Block, headingId: string)}
	<div
		class={block === "featured" ? "collection-row" : "collection-grid"}
		role="list"
		aria-labelledby={headingId}
		{@attach rovingFocus({
			selector: "[data-item-id]",
			grid: block !== "featured",
			onactive: (index) => (activeIndex[block] = index)
		})}
	>
		{#each blocks[block] as entry, index (entry.id)}
			<div class="collection-slot" role="listitem">
				{@render entryCard(entry, isTabStop(block, index))}
			</div>
		{/each}
	</div>
{/snippet}

<div class="type-section" data-section={section}>
	{#if blocks.all.length === 0}
		<p class="type-section-empty">{comingSoonText}</p>
	{:else}
		{#if blocks.featured.length > 0}
			<section class="collection-block" aria-labelledby="{sectionId}-featured">
				<h2 class="collection-heading" id="{sectionId}-featured">{featuredTitle}</h2>
				{@render entryList("featured", `${sectionId}-featured`)}
			</section>
		{/if}

		<section class="collection-block" aria-labelledby="{sectionId}-owned">
			<h2 class="collection-heading" id="{sectionId}-owned">{ownedTitle}</h2>
			{#if blocks.owned.length > 0}
				{@render entryList("owned", `${sectionId}-owned`)}
			{/if}
			{#if ownsOnlyDefaults}
				<div class="owned-empty pixel-corners">
					<p class="owned-empty-text">{emptyOwnedText}</p>
					<button
						type="button"
						class="browse-shop pixel-corners"
						onclick={() => storeNavigation.goto("shop")}
					>
						<span>{browseShopLabel}</span>
						<span class="pixelart-icons-font-chevron-right" aria-hidden="true"></span>
					</button>
				</div>
			{/if}
		</section>

		<section class="collection-block" aria-labelledby="{sectionId}-all">
			<h2 class="collection-heading" id="{sectionId}-all">{allTitle}</h2>
			{@render entryList("all", `${sectionId}-all`)}
		</section>
	{/if}
</div>

<style>
	.type-section {
		display: flex;
		flex-direction: column;
		gap: 1.5rem;
		min-width: 0;
	}

	.collection-block {
		display: flex;
		flex-direction: column;
		gap: 0.75rem;
		min-width: 0;
	}

	.collection-heading {
		margin: 0;
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 1.1rem;
		letter-spacing: 0.08em;
		text-transform: uppercase;
		overflow-wrap: anywhere;
		color: var(--backdrop-text-h);
	}

	.collection-grid {
		display: grid;
		grid-template-columns: repeat(auto-fill, minmax(8.5rem, 1fr));
		gap: 0.75rem;
	}

	/* INFO: the row scrolls inside itself, so the page never scrolls sideways. */
	.collection-row {
		display: grid;
		grid-auto-flow: column;
		grid-auto-columns: 8.5rem;
		gap: 0.75rem;
		padding: 0.25rem 0.125rem 0.5rem;
		overflow-x: auto;
		overscroll-behavior-x: contain;
		scroll-snap-type: x mandatory;
		scroll-padding-inline: 0.125rem;
		scrollbar-width: thin;
		scrollbar-color: var(--accent) transparent;
	}

	.collection-slot {
		display: flex;
		min-width: 0;
		scroll-snap-align: start;
	}

	.collection-slot > :global(*) {
		flex: 1;
	}

	.owned-empty {
		display: flex;
		flex-wrap: wrap;
		align-items: center;
		justify-content: space-between;
		gap: 0.75rem;
		padding: 1rem;
		border: 2px solid var(--border);
		background: var(--surface-deep);
	}

	.owned-empty-text,
	.type-section-empty {
		margin: 0;
		font-family: var(--tiny);
		font-size: 0.9rem;
	}

	.owned-empty-text {
		color: var(--text);
	}

	.type-section-empty {
		padding: 2rem 1rem;
		text-align: center;
		color: var(--backdrop-text);
	}

	.browse-shop {
		display: inline-flex;
		flex: 0 0 auto;
		align-items: center;
		gap: 0.3rem;
		min-width: 44px;
		min-height: 44px;
		padding: 0 0.75rem;
		border: 2px solid var(--accent);
		background: var(--surface-deep);
		color: var(--accent);
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 0.8rem;
		letter-spacing: 0.06em;
		text-transform: uppercase;
		white-space: nowrap;
		cursor: pointer;
	}

	.browse-shop:hover {
		background: var(--accent-bg);
		color: var(--accent-h);
	}

	/* INFO: the notch clip hides an outside outline, so draw it inside. */
	.browse-shop:focus-visible {
		outline: 2px solid var(--accent);
		outline-offset: -6px;
	}
</style>
