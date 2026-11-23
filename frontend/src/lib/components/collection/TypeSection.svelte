<!-- One My Collection section for the table types (cards, board, background)
     and rule sets: a Featured row of unowned picks, an Owned grid and an All
     grid. Cards split into Card faces and Card backs groups, each with its
     own lists; a group with no items draws nothing. Each table slot's
     built-in Default tile leads the Owned grid, and the Shop prompt shows
     only when that grid is truly empty. Each row or grid keeps one tab stop
     that the arrow keys move. A section with no items says it is coming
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
	type Group = {
		id: string;
		/** A subsection heading; null for a section with one list group. */
		label: string | null;
		blocks: Record<Block, Entry[]>;
	};

	const CARD_GROUP_LABELS: Record<string, { key: string; fallback: string }> = {
		card_face: { key: "collection_card_faces", fallback: "Card faces" },
		card_back: { key: "collection_card_backs", fallback: "Card backs" }
	};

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

	/**
	 * The list groups of the section. Cards split into one group per slot so
	 * faces and backs get their own heading and Featured/Owned/All lists; the
	 * other sections stay one group. A group with no items draws nothing.
	 */
	const groups = $derived.by((): Group[] => {
		if (section === "rules") {
			const ruleSets = collectionRuleSets();
			if (ruleSets.length === 0) return [];
			return [
				{
					id: "rules",
					label: null,
					blocks: { featured: [], owned: ruleSets.filter(isRuleSetOwned), all: ruleSets }
				}
			];
		}
		const catalogue = getCatalogue();
		const allDefaults = defaultEntries(section);
		const slots = sectionSlots(section);
		const split = section === "cards";
		const slotGroups = split
			? slots.map((slot) => ({ id: slot, slots: [slot], label: CARD_GROUP_LABELS[slot] }))
			: [{ id: section, slots, label: null }];
		return slotGroups
			.map(({ id, slots: groupSlots, label }) => {
				const items = buildSectionItems({
					slots: groupSlots,
					catalogue,
					owned,
					featuredIds: catalogue.curation.hero,
					nowMs
				});
				const defaults = allDefaults.filter((entry) => groupSlots.includes(entry.slot));
				return {
					id,
					label: label ? shopItemText(label.key, label.fallback, locale) : null,
					blocks: { ...items, owned: [...defaults, ...items.owned] }
				};
			})
			.filter((group) => group.blocks.all.length > 0);
	});

	let activeIndex = $state<Record<string, number>>({});

	/** A new section starts every tab stop on the first tile. */
	$effect(() => {
		void section;
		activeIndex = {};
	});

	function blockKey(group: Group, block: Block): string {
		return `${group.id}:${block}`;
	}

	function isTabStop(group: Group, block: Block, index: number): boolean {
		const active = activeIndex[blockKey(group, block)] ?? 0;
		return index === Math.min(active, group.blocks[block].length - 1);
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

{#snippet entryList(group: Group, block: Block, headingId: string)}
	<div
		class={block === "featured" ? "collection-row" : "collection-grid"}
		role="list"
		aria-labelledby={headingId}
		{@attach rovingFocus({
			selector: "[data-item-id]",
			grid: block !== "featured",
			onactive: (index) => (activeIndex[blockKey(group, block)] = index)
		})}
	>
		{#each group.blocks[block] as entry, index (entry.id)}
			<div class="collection-slot" role="listitem">
				{@render entryCard(entry, isTabStop(group, block, index))}
			</div>
		{/each}
	</div>
{/snippet}

<div class="type-section" data-section={section}>
	{#if groups.length === 0}
		<p class="type-section-empty">{comingSoonText}</p>
	{:else}
		{#each groups as group (group.id)}
			<div class="collection-group" data-group={group.id}>
				{#if group.label}
					<h2 class="collection-heading collection-group-heading">{group.label}</h2>
				{/if}

				{#if group.blocks.featured.length > 0}
					<section class="collection-block" aria-labelledby="{sectionId}-{group.id}-featured">
						<svelte:element
							this={group.label ? "h3" : "h2"}
							class="collection-heading"
							id="{sectionId}-{group.id}-featured"
						>
							{featuredTitle}
						</svelte:element>
						{@render entryList(group, "featured", `${sectionId}-${group.id}-featured`)}
					</section>
				{/if}

				<section class="collection-block" aria-labelledby="{sectionId}-{group.id}-owned">
					<svelte:element
						this={group.label ? "h3" : "h2"}
						class="collection-heading"
						id="{sectionId}-{group.id}-owned"
					>
						{ownedTitle}
					</svelte:element>
					{#if group.blocks.owned.length > 0}
						{@render entryList(group, "owned", `${sectionId}-${group.id}-owned`)}
					{:else}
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

				<section class="collection-block" aria-labelledby="{sectionId}-{group.id}-all">
					<svelte:element
						this={group.label ? "h3" : "h2"}
						class="collection-heading"
						id="{sectionId}-{group.id}-all"
					>
						{allTitle}
					</svelte:element>
					{@render entryList(group, "all", `${sectionId}-${group.id}-all`)}
				</section>
			</div>
		{/each}
	{/if}
</div>

<style>
	.type-section {
		display: flex;
		flex-direction: column;
		gap: 1.5rem;
		min-width: 0;
	}

	.collection-group {
		display: flex;
		flex-direction: column;
		gap: 1.25rem;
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

	.collection-group-heading {
		font-size: 1.25rem;
		color: var(--text-h);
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
