<!-- The customisation hub: the Bedrock-style avatar wardrobe. The left panel
     holds the "For you" suggestion row and the avatar category list; the right
     panel holds the live preview and the selected category's items. Avatar
     categories hand over to the Wardrobe editor with their slot preselected. -->
<script lang="ts">
	import { onMount } from "svelte";
	import AvatarStage from "$components/shop/AvatarStage.svelte";
	import ShopBackdrop from "$components/shop/ShopBackdrop.svelte";
	import CategoryRow from "$components/customisation/CategoryRow.svelte";
	import ItemTile from "$components/customisation/ItemTile.svelte";
	import { HOME_BACKGROUND_HINT_CSS } from "$lib/shaders/homePalette";
	import { getCatalogue } from "$lib/avatar/catalogue";
	import { defaultLoadout } from "$lib/avatar/defaultLoadout";
	import { itemPreviewLoadout } from "$lib/avatar/previewLoadout";
	import type { AvatarSlot, CatalogueItem } from "$lib/avatar/types";
	import { storeAvatar } from "$stores/avatar.svelte";
	import { storeAuth } from "$stores/auth.svelte";
	import { storeI18n } from "$stores/i18n.svelte";
	import { storeNavigation } from "$stores/navigation.svelte";
	import { storeShop } from "$stores/shop.svelte";
	import * as messages from "$lib/paraglide/messages.js";

	type CategoryId =
		"bases" | "hairs" | "eyes" | "mouths" | "facial_hair" | "bodywear" | "motifs" | "sets";

	interface CategoryDef {
		id: CategoryId;
		key: string;
		fallback: string;
	}

	interface AvatarCategoryDef extends CategoryDef {
		slot: AvatarSlot;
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

	/** The slots the hub lists; every other catalogue item belongs to the Shop. */
	const AVATAR_SLOTS = new Set<AvatarSlot>(AVATAR_CATEGORIES.map((category) => category.slot));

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

	const locale = $derived(storeI18n.locale);

	function label(def: CategoryDef): string {
		return customisationText(def.key, def.fallback, locale);
	}

	let activeCategory = $state<CategoryId>("bases");

	const activeAvatarCategory = $derived(
		AVATAR_CATEGORIES.find((category) => category.id === activeCategory) ?? null
	);

	const activeLabel = $derived(
		label(
			AVATAR_CATEGORIES.find((category) => category.id === activeCategory) ?? AVATAR_CATEGORIES[0]
		)
	);

	const forYouLabel = $derived(customisationText("customisation_for_you", "For you", locale));
	const categoriesLabel = $derived(
		customisationText("customisation_categories", "Customisation categories", locale)
	);
	const previewLabel = $derived(customisationText("customisation_preview", "Preview", locale));
	const editLookLabel = $derived(customisationText("wardrobe_edit_look", "Edit look", locale));
	const emptyLabel = $derived(customisationText("shop_empty_slot", "Nothing here yet.", locale));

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

	/** The global suggestion row: every popular avatar item, deduplicated. */
	const globalForYou = $derived.by(() => {
		const byId = new Map(catalogue.items.map((item) => [item.id, item]));
		const seen = new Set<string>();
		const items: CatalogueItem[] = [];
		for (const entry of storeShop.popular) {
			const item = byId.get(entry.item);
			if (!item || seen.has(item.id) || !AVATAR_SLOTS.has(item.slot)) continue;
			seen.add(item.id);
			items.push(item);
		}
		return items;
	});

	/** The selected tile's item, or null for a bare preview. */
	let selected = $state<CatalogueItem | null>(null);

	const selectedKey = $derived(selected === null ? "" : `item:${selected.id}`);

	const baseLoadout = $derived(storeAvatar.loadout ?? defaultLoadout());

	/** The stage look: the saved look with the selected avatar item worn on top. */
	const previewLoadout = $derived(
		selected === null
			? baseLoadout
			: itemPreviewLoadout(selected, baseLoadout, ownedIds.has(selected.id))
	);

	function selectCategory(id: CategoryId): void {
		activeCategory = id;
	}

	function selectItem(item: CatalogueItem): void {
		selected = item;
		// INFO: buying stays in the Shop; the hub only links there.
		if (!ownedIds.has(item.id)) storeNavigation.goto("shop");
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
			</nav>
		</aside>

		<div class="customisation-right">
			<section
				class="customisation-preview"
				aria-label={previewLabel}
				data-preview-item={selected?.id ?? ""}
				data-preview-shape={previewLoadout.shape}
				data-preview-skin={previewLoadout.skin}
				data-preview-eyes={previewLoadout.slots.eyes?.item ?? ""}
				data-preview-head-top={previewLoadout.slots.head_top?.item ?? ""}
			>
				<AvatarStage loadout={previewLoadout} />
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

				{#if activeAvatarCategory}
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

	.customisation-preview {
		display: grid;
		place-items: center;
		height: clamp(16rem, 42vh, 30rem);
		min-height: 16rem;
		overflow: hidden;
		border: 2px solid var(--border);
		background: color-mix(in srgb, var(--surface-deep) 82%, transparent);
	}

	.customisation-content {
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

	@media (max-width: 900px) {
		.customisation-shelf {
			grid-template-columns: minmax(0, 1fr);
		}

		.customisation-left {
			position: static;
		}
	}
</style>
