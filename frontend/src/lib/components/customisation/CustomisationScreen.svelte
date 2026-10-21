<!-- The customisation hub: the Bedrock-style shelf. The left panel holds the
     "For you" suggestion row and the category list; the right panel holds the
     live preview, the selected category's content and its description.
     Avatar categories hand over to the Wardrobe editor with their slot
     preselected; table cosmetics equip through the cosmetics endpoint; rule
     sets link to the Shop while unowned. -->
<script lang="ts">
	import { onMount } from "svelte";
	import AvatarStage from "$components/shop/AvatarStage.svelte";
	import ShopBackdrop from "$components/shop/ShopBackdrop.svelte";
	import RuleSetCard from "$components/shop/RuleSetCard.svelte";
	import CategoryRow from "$components/customisation/CategoryRow.svelte";
	import ItemTile, { cosmeticArtUrl } from "$components/customisation/ItemTile.svelte";
	import { itemLabelKey, shopItemText } from "$components/shop/ItemCard.svelte";
	import { HOME_BACKGROUND_HINT_CSS } from "$lib/shaders/homePalette";
	import { getCatalogue } from "$lib/avatar/catalogue";
	import { defaultLoadout } from "$lib/avatar/defaultLoadout";
	import { itemPreviewLoadout } from "$lib/avatar/previewLoadout";
	import { getRuleCatalogue, isRuleSetAvailable } from "$lib/shop/rules";
	import type { RuleSetItem } from "$lib/shop/rules";
	import { rarityLabelKey } from "$lib/shop/rarity";
	import type { AvatarSlot, CatalogueItem, CosmeticSlot } from "$lib/avatar/types";
	import { storeAvatar } from "$stores/avatar.svelte";
	import { storeAuth } from "$stores/auth.svelte";
	import { storeCosmetics } from "$stores/cosmetics.svelte";
	import { storeI18n } from "$stores/i18n.svelte";
	import { storeNavigation } from "$stores/navigation.svelte";
	import { storeShop } from "$stores/shop.svelte";
	import * as messages from "$lib/paraglide/messages.js";

	type AvatarCategoryId =
		"bases" | "hairs" | "eyes" | "mouths" | "facial_hair" | "bodywear" | "motifs" | "sets";

	type CategoryId = AvatarCategoryId | "table" | "rules";

	interface CategoryDef {
		id: CategoryId;
		key: string;
		fallback: string;
	}

	interface AvatarCategoryDef extends CategoryDef {
		id: AvatarCategoryId;
		slot: AvatarSlot;
	}

	interface TableCategoryDef extends CategoryDef {
		slot: CosmeticSlot;
	}

	/** The avatar categories, in shelf order, and the slot each one edits. */
	const AVATAR_CATEGORIES: AvatarCategoryDef[] = [
		{ id: "bases", key: "customisation_cat_bases", fallback: "Bases", slot: "shape" },
		{ id: "hairs", key: "customisation_cat_hairs", fallback: "Hairs", slot: "head_top" },
		{ id: "eyes", key: "customisation_cat_eyes", fallback: "Eyes", slot: "eyes" },
		{ id: "mouths", key: "customisation_cat_mouths", fallback: "Mouths", slot: "mouth" },
		{
			id: "facial_hair",
			key: "customisation_cat_facial_hair",
			fallback: "Facial hair",
			slot: "mask"
		},
		{ id: "bodywear", key: "customisation_cat_bodywear", fallback: "Bodywear", slot: "bodywear" },
		{ id: "motifs", key: "customisation_cat_motifs", fallback: "Motifs", slot: "motif" },
		{ id: "sets", key: "customisation_cat_sets", fallback: "Sets", slot: "set" }
	];

	/** The table sub-categories, each with the cosmetic slot it equips. */
	const TABLE_CATEGORIES: TableCategoryDef[] = [
		{
			id: "table",
			key: "customisation_table_card_face",
			fallback: "Card face",
			slot: "card_face"
		},
		{
			id: "table",
			key: "customisation_table_card_back",
			fallback: "Card back",
			slot: "card_back"
		},
		{
			id: "table",
			key: "customisation_table_playmat",
			fallback: "Playmat",
			slot: "playmat"
		}
	];

	const TABLE_CATEGORY: CategoryDef = {
		id: "table",
		key: "customisation_cat_table",
		fallback: "Table"
	};

	const RULES_CATEGORY: CategoryDef = {
		id: "rules",
		key: "customisation_cat_rules",
		fallback: "Rules"
	};

	/** Resolve a customisation message key, falling back to its English default. */
	function customisationText(key: string, fallback: string, locale: string): string {
		const translate = (messages as Record<string, unknown>)[key];
		if (typeof translate !== "function") return fallback;
		const value = (translate as (inputs: object, options: { locale: string }) => unknown)(
			{},
			{ locale }
		);
		return typeof value === "string" && value.length > 0 ? value : fallback;
	}

	const catalogue = getCatalogue();
	const ruleCatalogue = getRuleCatalogue();
	// INFO: one "now" for the whole mount, so an item does not vanish mid-browse.
	const nowMs = Date.now();

	const locale = $derived(storeI18n.locale);

	function label(def: CategoryDef): string {
		return customisationText(def.key, def.fallback, locale);
	}

	const CATEGORIES = $derived([...AVATAR_CATEGORIES, TABLE_CATEGORY, RULES_CATEGORY]);
	const tableCategories = $derived(
		TABLE_CATEGORIES.map((def) => ({
			slot: def.slot,
			label: label(def)
		}))
	);

	let activeCategory = $state<CategoryId>("bases");

	const activeAvatarCategory = $derived(
		AVATAR_CATEGORIES.find((category) => category.id === activeCategory) ?? null
	);

	const activeLabel = $derived(
		label(CATEGORIES.find((category) => category.id === activeCategory) ?? CATEGORIES[0])
	);

	const forYouLabel = $derived(customisationText("customisation_for_you", "For you", locale));
	const categoriesLabel = $derived(
		customisationText("customisation_categories", "Customisation categories", locale)
	);
	const previewLabel = $derived(customisationText("customisation_preview", "Preview", locale));
	const descriptionLabel = $derived(
		customisationText("customisation_description", "Description", locale)
	);
	const descriptionEmpty = $derived(
		customisationText(
			"customisation_description_empty",
			"Choose a category to see its items.",
			locale
		)
	);
	const editLookLabel = $derived(customisationText("wardrobe_edit_look", "Edit look", locale));
	const equipLabel = $derived(customisationText("customisation_equip", "Equip", locale));
	const equippedLabel = $derived(customisationText("customisation_equipped", "Equipped", locale));
	const emptyLabel = $derived(customisationText("shop_empty_slot", "Nothing here yet.", locale));
	const shopLabel = $derived(customisationText("nav_shop", "Shop", locale));
	const currencyName = $derived(shopItemText("shop_currency_name", "Blank", locale));
	const ownedLabel = $derived(shopItemText("shop_owned", "OWNED", locale));

	/** Every catalogue item the account owns, with the starters free for all. */
	const ownedIds = $derived.by(() => {
		const ids = new Set<string>(storeShop.owned);
		for (const item of catalogue.items) if (item.starter === true) ids.add(item.id);
		return ids;
	});

	/** The owned items of one slot plus its starters, in catalogue order. */
	function slotItems(slot: AvatarSlot): CatalogueItem[] {
		return catalogue.items.filter((item) => item.slot === slot && ownedIds.has(item.id));
	}

	/** The popular items that belong to `slot`, in popularity order. */
	function popularForSlot(slot: AvatarSlot): CatalogueItem[] {
		const byId = new Map(catalogue.items.map((item) => [item.id, item]));
		const seen = new Set<string>();
		const items: CatalogueItem[] = [];
		for (const entry of storeShop.popular) {
			const item = byId.get(entry.item);
			if (!item || item.slot !== slot || seen.has(item.id)) continue;
			seen.add(item.id);
			items.push(item);
		}
		return items;
	}

	/** The slot's normal list, with the For you row removed so nothing repeats. */
	function normalForSlot(slot: AvatarSlot): CatalogueItem[] {
		const suggested = new Set(popularForSlot(slot).map((item) => item.id));
		return slotItems(slot).filter((item) => !suggested.has(item.id));
	}

	/** The global suggestion row: every popular catalogue item, deduplicated. */
	const globalForYou = $derived.by(() => {
		const byId = new Map(catalogue.items.map((item) => [item.id, item]));
		const seen = new Set<string>();
		const items: CatalogueItem[] = [];
		for (const entry of storeShop.popular) {
			const item = byId.get(entry.item);
			if (!item || seen.has(item.id)) continue;
			seen.add(item.id);
			items.push(item);
		}
		return items;
	});

	/** The rule sets the hub may list, in catalogue order. */
	const visibleRules = $derived(
		[...ruleCatalogue.items]
			.filter((item) => item.hidden !== true && isRuleSetAvailable(item, nowMs))
			.sort((a, b) => a.order - b.order)
	);

	function popularRules(): RuleSetItem[] {
		const byId = new Map(visibleRules.map((item) => [item.id, item]));
		const seen = new Set<string>();
		const items: RuleSetItem[] = [];
		for (const entry of storeShop.popular) {
			const item = byId.get(entry.item);
			if (!item || seen.has(item.id)) continue;
			seen.add(item.id);
			items.push(item);
		}
		return items;
	}

	function normalRules(): RuleSetItem[] {
		const suggested = new Set(popularRules().map((item) => item.id));
		return visibleRules.filter((item) => !suggested.has(item.id));
	}

	function ruleOwned(item: RuleSetItem): boolean {
		return item.starter === true || ownedIds.has(item.id);
	}

	/** The selected tile's item or rule set, or null for a bare preview. */
	let selected = $state<
		{ kind: "item"; item: CatalogueItem } | { kind: "rule"; item: RuleSetItem } | null
	>(null);

	const selectedKey = $derived(selected === null ? "" : `${selected.kind}:${selected.item.id}`);

	const baseLoadout = $derived(storeAvatar.loadout ?? defaultLoadout());

	/** The stage look: the bare saved look plus the selected avatar item. */
	const previewLoadout = $derived.by(() => {
		if (selected?.kind === "item" && cosmeticArtUrl(selected.item) === null) {
			return itemPreviewLoadout(selected.item, baseLoadout, ownedIds.has(selected.item.id));
		}
		return baseLoadout;
	});

	/** The selected table cosmetic, shown in place of the avatar stage. */
	const previewArt = $derived(selected?.kind === "item" ? cosmeticArtUrl(selected.item) : null);

	const selectedName = $derived.by(() => {
		if (selected === null) return "";
		return shopItemText(itemLabelKey(selected.item.id), selected.item.name, locale);
	});

	const selectedMeta = $derived.by(() => {
		if (selected === null) return "";
		if (selected.kind === "rule") {
			return shopItemText(rarityLabelKey(selected.item.rarity), selected.item.rarity, locale);
		}
		return ownedIds.has(selected.item.id) ? ownedLabel : `${currencyName} ${selected.item.price}`;
	});

	function selectCategory(id: CategoryId): void {
		activeCategory = id;
	}

	function selectItem(item: CatalogueItem): void {
		selected = { kind: "item", item };
		// INFO: buying stays in the Shop; the hub only links there.
		if (!ownedIds.has(item.id)) storeNavigation.goto("shop");
	}

	function selectRule(item: RuleSetItem): void {
		selected = { kind: "rule", item };
	}

	function isEquipped(slot: CosmeticSlot, id: string): boolean {
		return storeCosmetics.slots[slot] === id;
	}

	function cosmeticAction(slot: CosmeticSlot, id: string): string {
		return isEquipped(slot, id) ? equippedLabel : equipLabel;
	}

	async function equipCosmetic(slot: CosmeticSlot, item: CatalogueItem): Promise<void> {
		selected = { kind: "item", item };
		await storeCosmetics.equip(slot, item.id);
	}

	function openWardrobe(slot: AvatarSlot): void {
		storeNavigation.openWardrobe(slot);
	}

	onMount(() => {
		// INFO: the App hydrates the loadout after the session check; this covers
		// a cold deep link on the hub before that effect has run.
		if (storeAuth.isLoggedIn && storeAvatar.loadout === null && storeAvatar.status === "idle") {
			void storeAvatar.fetchMine();
		}
		if (storeAuth.isLoggedIn && storeCosmetics.status === "idle") {
			void storeCosmetics.fetch();
		}
		if (storeAuth.isLoggedIn && storeShop.status === "idle") {
			void storeShop.fetchMine();
		}
		void storeShop.fetchPopular();
	});
</script>

{#snippet itemTiles(items: CatalogueItem[])}
	{#each items as item (item.id)}
		<ItemTile
			{item}
			owned={ownedIds.has(item.id)}
			selected={selectedKey === `item:${item.id}`}
			loadout={baseLoadout}
			onselect={() => selectItem(item)}
		/>
	{/each}
{/snippet}

{#snippet cosmeticTiles(items: CatalogueItem[], slot: CosmeticSlot)}
	{#each items as item (item.id)}
		<ItemTile
			{item}
			owned={ownedIds.has(item.id)}
			selected={selectedKey === `item:${item.id}`}
			loadout={baseLoadout}
			actionLabel={cosmeticAction(slot, item.id)}
			actionDisabled={isEquipped(slot, item.id)}
			onselect={() => selectItem(item)}
			onaction={() => void equipCosmetic(slot, item)}
		/>
	{/each}
{/snippet}

{#snippet ruleTiles(items: RuleSetItem[])}
	{#each items as item (item.id)}
		<RuleSetCard
			{item}
			owned={ruleOwned(item)}
			selected={selectedKey === `rule:${item.id}`}
			onselect={() => selectRule(item)}
			shopHref="/shop"
			{shopLabel}
			onshop={() => storeNavigation.goto("shop")}
		/>
	{/each}
{/snippet}

<div class="customisation-screen" style:background-color={HOME_BACKGROUND_HINT_CSS}>
	<ShopBackdrop dim={0.45} />

	<div class="customisation-shelf">
		<aside class="customisation-left">
			{#if globalForYou.length > 0}
				<section class="customisation-suggestions" aria-label={forYouLabel}>
					<h2 class="customisation-section-title font-heading">{forYouLabel}</h2>
					<CategoryRow label={forYouLabel} items={globalForYou} variant="for-you">
						{@render itemTiles(globalForYou)}
					</CategoryRow>
				</section>
			{/if}

			<nav class="customisation-categories" aria-label={categoriesLabel}>
				{#each AVATAR_CATEGORIES as category (category.id)}
					<button
						type="button"
						class="customisation-category font-tiny"
						data-category={category.id}
						aria-current={activeCategory === category.id ? "page" : undefined}
						onclick={() => selectCategory(category.id)}
					>
						{label(category)}
					</button>
				{/each}

				<hr class="customisation-divider" />

				<button
					type="button"
					class="customisation-category font-tiny"
					data-category={TABLE_CATEGORY.id}
					aria-current={activeCategory === TABLE_CATEGORY.id ? "page" : undefined}
					onclick={() => selectCategory(TABLE_CATEGORY.id)}
				>
					{label(TABLE_CATEGORY)}
				</button>

				<button
					type="button"
					class="customisation-category font-tiny"
					data-category={RULES_CATEGORY.id}
					aria-current={activeCategory === RULES_CATEGORY.id ? "page" : undefined}
					onclick={() => selectCategory(RULES_CATEGORY.id)}
				>
					{label(RULES_CATEGORY)}
				</button>
			</nav>
		</aside>

		<div class="customisation-right">
			<section
				class="customisation-preview"
				aria-label={previewLabel}
				data-preview-item={selected?.item.id ?? ""}
				data-preview-shape={previewLoadout.shape}
				data-preview-skin={previewLoadout.skin}
				data-preview-eyes={previewLoadout.slots.eyes?.item ?? ""}
				data-preview-head-top={previewLoadout.slots.head_top?.item ?? ""}
			>
				{#if previewArt}
					<img class="customisation-preview-art" src={previewArt} alt="" />
				{:else}
					<AvatarStage loadout={previewLoadout} />
				{/if}
			</section>

			<section
				class="customisation-content"
				aria-label={activeLabel}
				data-active-category={activeCategory}
			>
				<div class="customisation-content-header">
					<h2 class="customisation-section-title font-heading">{activeLabel}</h2>
					{#if activeAvatarCategory}
						<button
							type="button"
							class="btn-secondary customisation-edit"
							onclick={() => openWardrobe(activeAvatarCategory.slot)}
						>
							{editLookLabel}
						</button>
					{/if}
				</div>

				{#if activeCategory === "table"}
					{#each tableCategories as group (group.slot)}
						<div class="customisation-table-group" data-table-slot={group.slot}>
							<h3 class="customisation-table-title font-tiny">{group.label}</h3>
							<CategoryRow
								label={forYouLabel}
								items={popularForSlot(group.slot)}
								variant="for-you"
								showTitle
							>
								{@render cosmeticTiles(popularForSlot(group.slot), group.slot)}
							</CategoryRow>
							<CategoryRow label={group.label} items={normalForSlot(group.slot)} {emptyLabel}>
								{@render cosmeticTiles(normalForSlot(group.slot), group.slot)}
							</CategoryRow>
						</div>
					{/each}
				{:else if activeCategory === "rules"}
					<CategoryRow label={forYouLabel} items={popularRules()} variant="for-you" showTitle>
						{@render ruleTiles(popularRules())}
					</CategoryRow>
					<CategoryRow label={activeLabel} items={normalRules()} {emptyLabel}>
						{@render ruleTiles(normalRules())}
					</CategoryRow>
				{:else if activeAvatarCategory}
					<CategoryRow
						label={forYouLabel}
						items={popularForSlot(activeAvatarCategory.slot)}
						variant="for-you"
						showTitle
					>
						{@render itemTiles(popularForSlot(activeAvatarCategory.slot))}
					</CategoryRow>
					<CategoryRow
						label={activeLabel}
						items={normalForSlot(activeAvatarCategory.slot)}
						{emptyLabel}
					>
						{@render itemTiles(normalForSlot(activeAvatarCategory.slot))}
					</CategoryRow>
				{/if}
			</section>

			<section class="customisation-description" aria-label={descriptionLabel}>
				<h2 class="customisation-section-title font-heading">{descriptionLabel}</h2>
				{#if selected}
					<p class="customisation-description-text font-tiny" data-selected-item={selected.item.id}>
						{selectedName}
					</p>
					<p class="customisation-description-text font-tiny">{selectedMeta}</p>
				{:else}
					<p class="customisation-description-text font-tiny">{descriptionEmpty}</p>
				{/if}
			</section>
		</div>
	</div>
</div>

<style>
	.customisation-screen {
		position: relative;
		display: flex;
		flex-direction: column;
		/* Fill the shell's main pane and scroll inside it, so the shader
		   backdrop and the shelf never spill past the TopBar/NavBar chrome. */
		height: 100%;
		min-height: 0;
		overflow-y: auto;
		padding: 1rem;
	}

	.customisation-shelf {
		position: relative;
		z-index: 1;
		display: grid;
		grid-template-columns: minmax(13rem, 17rem) minmax(0, 1fr);
		gap: 1rem;
		align-items: start;
	}

	.customisation-left {
		position: sticky;
		top: 0;
		display: flex;
		flex-direction: column;
		gap: 1rem;
		padding: 0.75rem;
		border: 2px solid var(--border);
		background: color-mix(in srgb, var(--surface-deep) 82%, transparent);
	}

	.customisation-right {
		display: flex;
		flex-direction: column;
		gap: 1rem;
		min-width: 0;
	}

	.customisation-section-title {
		margin: 0;
		color: var(--text-h);
		font-size: var(--text-small);
		letter-spacing: 0.06em;
		text-transform: uppercase;
	}

	.customisation-suggestions {
		display: flex;
		flex-direction: column;
		gap: 0.5rem;
	}

	/* The suggestion panel is narrow; three tiles across keep them readable. */
	.customisation-suggestions :global(.category-row-grid) {
		grid-template-columns: repeat(3, minmax(0, 1fr));
	}

	.customisation-categories {
		display: flex;
		flex-direction: column;
		gap: 0.2rem;
	}

	.customisation-category {
		width: 100%;
		padding: 0.5rem 0.6rem;
		border: none;
		border-left: 3px solid transparent;
		border-radius: 0;
		background: transparent;
		clip-path: none;
		color: var(--text);
		text-align: left;
		cursor: pointer;
		transition:
			color 0.12s ease,
			background 0.12s ease;
	}

	.customisation-category:hover,
	.customisation-category:focus-visible {
		background: color-mix(in srgb, var(--surface) 70%, transparent);
		color: var(--text-h);
	}

	.customisation-category[aria-current="page"] {
		border-left-color: var(--accent);
		background: color-mix(in srgb, var(--surface) 85%, transparent);
		color: var(--accent);
	}

	.customisation-divider {
		width: 100%;
		margin: 0.35rem 0;
		border: 0;
		border-top: 2px solid var(--border);
	}

	.customisation-preview {
		display: grid;
		place-items: center;
		height: clamp(16rem, 42vh, 30rem);
		min-height: 16rem;
		overflow: hidden;
		border: 2px solid var(--border);
		background: color-mix(in srgb, var(--surface-deep) 82%, transparent);
	}

	.customisation-preview-art {
		display: block;
		max-width: 100%;
		max-height: 100%;
		object-fit: contain;
		image-rendering: pixelated;
	}

	.customisation-content,
	.customisation-description {
		display: flex;
		flex-direction: column;
		gap: 0.6rem;
		padding: 0.85rem;
		border: 2px solid var(--border);
		background: color-mix(in srgb, var(--surface-deep) 82%, transparent);
	}

	.customisation-content-header {
		display: flex;
		align-items: center;
		justify-content: space-between;
		gap: 0.75rem;
	}

	.customisation-edit {
		padding: 0.25rem 0.6rem;
		font-size: var(--text-small);
	}

	.customisation-description-text {
		margin: 0;
		color: var(--text);
	}

	.customisation-table-group {
		display: flex;
		flex-direction: column;
		gap: 0.4rem;
	}

	.customisation-table-title {
		margin: 0;
		color: var(--text-h);
	}

	@media (max-width: 900px) {
		.customisation-shelf {
			grid-template-columns: minmax(0, 1fr);
		}

		.customisation-left {
			position: static;
		}
	}
</style>
