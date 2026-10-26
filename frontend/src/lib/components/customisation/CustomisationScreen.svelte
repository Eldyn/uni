<!-- The customisation hub: the Bedrock-style avatar wardrobe. The left panel
     holds the avatar category list, the middle the item grid with one global
     "For you" strip, and the right the live preview with the selected item's
     palette and swatches beneath it. Avatar categories hand over to the
     Wardrobe editor with their slot preselected. -->
<script lang="ts">
	import { onMount } from "svelte";
	import AvatarStage from "$components/shop/AvatarStage.svelte";
	import ShopBackdrop from "$components/shop/ShopBackdrop.svelte";
	import CategoryRow from "$components/customisation/CategoryRow.svelte";
	import ItemTile from "$components/customisation/ItemTile.svelte";
	import ColourRow from "$components/wardrobe/ColourRow.svelte";
	import { HOME_BACKGROUND_HINT_CSS } from "$lib/shaders/homePalette";
	import { getCatalogue } from "$lib/avatar/catalogue";
	import { defaultLoadout } from "$lib/avatar/defaultLoadout";
	import { cloneLoadout, equip, isDirty, setColour } from "$lib/avatar/draftLoadout";
	import type { AvatarSlot, CatalogueItem, Loadout, Swatch } from "$lib/avatar/types";
	import { storeAvatar } from "$stores/avatar.svelte";
	import { storeAuth } from "$stores/auth.svelte";
	import { storeI18n } from "$stores/i18n.svelte";
	import { storeNavigation } from "$stores/navigation.svelte";
	import { storeNavContext } from "$stores/navContext.svelte";
	import { storeShopSpace } from "$stores/shopSpace.svelte";
	import type { CollectionSection } from "$stores/shopSpace.svelte";
	import { collectionNavItems } from "$lib/shop/navItems";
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
	const saveLabel = $derived(customisationText("wardrobe_save", "SAVE", locale));
	const discardLabel = $derived(
		customisationText("wardrobe_discard_changes", "Discard Changes", locale)
	);
	const coloursLabel = $derived(customisationText("wardrobe_colours", "Colours", locale));
	const palettesLabel = $derived(customisationText("wardrobe_palettes", "Palettes", locale));
	const noneLabel = $derived(customisationText("wardrobe_none", "None", locale));
	const skinLabel = $derived(customisationText("wardrobe_skin", "Skin", locale));
	const lockedLabel = $derived(
		customisationText("wardrobe_swatch_locked", "Buy this color in the Shop", locale)
	);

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

	/** One row of suggestions, so every category offers the same small strip. */
	const FOR_YOU_LIMIT = 8;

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
			if (items.length === FOR_YOU_LIMIT) break;
		}
		return items;
	});

	/** The selected tile's item, or null for a bare preview. */
	let selected = $state<CatalogueItem | null>(null);

	const selectedKey = $derived(selected === null ? "" : `item:${selected.id}`);

	const guest = $derived(storeAuth.isGuest);
	const saved = $derived<Loadout>(storeAvatar.loadout ?? defaultLoadout());
	let draft = $state<Loadout>(cloneLoadout(storeAvatar.loadout ?? defaultLoadout()));
	/** True once the player changes the draft, so a late loadout never overwrites it. */
	let userEdited = $state(false);
	let saveError = $state<string | null>(null);

	// INFO: the App hydrates the loadout after the session check; adopt it as long
	// as the player has not edited the draft yet.
	$effect(() => {
		if (storeAvatar.loadout !== null && !userEdited) {
			draft = cloneLoadout(storeAvatar.loadout);
		}
	});

	$effect(() => {
		storeShopSpace.remember("collection");
		storeNavContext.current = {
			items: collectionNavItems(locale),
			// INFO: a getter, so picking a section restyles the nav without
			// re-registering the whole context.
			get activeId() {
				return storeShopSpace.section;
			},
			onSelect: (id) => (storeShopSpace.section = id as CollectionSection),
			onBack: () => storeNavigation.back()
		};
		return () => (storeNavContext.current = undefined);
	});

	const dirty = $derived(isDirty(draft, saved));

	const swatches = $derived<Swatch[]>(catalogue.palettes.flatMap((palette) => palette.swatches));

	/** Swatches from a paid palette the account does not own yet. */
	const lockedSwatches = $derived(
		new Set(
			catalogue.palettes
				.filter((palette) => palette.starter !== true)
				.flatMap((palette) =>
					palette.swatches
						.filter((swatch) => !storeShop.owned.has(swatch.id) && !storeShop.owned.has(palette.id))
						.map((swatch) => swatch.id)
				)
		)
	);

	const skinHex = $derived(swatches.find((swatch) => swatch.id === draft.skin)?.hex ?? "#000000");

	const selectedRegions = $derived(
		selected === null ? 0 : selected.slot === "shape" ? 1 : selected.regions
	);
	const selectedColours = $derived.by(() => {
		if (selected === null) return [];
		if (selected.slot === "shape") return [draft.skin];
		return draft.slots[selected.slot]?.colours ?? [];
	});
	const selectedRegionLabels = $derived(
		Array.from({ length: Math.max(1, selectedRegions) }, (_, index) => index + 1).map((region) =>
			customisationText(`wardrobe_region_${region}`, `Region ${region}`, locale)
		)
	);
	const showPalette = $derived(
		selected !== null && selectedRegions > 0 && selected.tint !== "none"
	);

	/** The English line for a rejected save, keyed by the server's error code. */
	const SAVE_FAILURE_TEXT: Record<string, [key: string, fallback: string]> = {
		not_owned: ["wardrobe_error_not_owned", "An item in this look is no longer yours."],
		swatch_not_owned: [
			"wardrobe_error_swatch_not_owned",
			"A colour in this look is no longer yours."
		],
		network: ["wardrobe_error_network", "Could not reach the server. Try again."]
	};

	const saveFailure = $derived.by(() => {
		if (saveError === null) return null;
		const entry = SAVE_FAILURE_TEXT[saveError];
		return entry
			? customisationText(entry[0], entry[1], locale)
			: customisationText("error_generic", "Something went wrong.", locale);
	});

	function selectCategory(id: CategoryId): void {
		if (id === activeCategory) return;
		activeCategory = id;
		selected = null;
	}

	function selectItem(item: CatalogueItem): void {
		selected = item;
		userEdited = true;
		draft = equip(draft, catalogue, item);
		// INFO: buying stays in the Shop; the hub only links there.
		if (!ownedIds.has(item.id)) storeNavigation.goto("shop");
	}

	function pickColour(region: number, swatchId: string): void {
		if (selected === null) return;
		userEdited = true;
		draft = setColour(draft, selected.slot, region, swatchId);
	}

	async function save(): Promise<void> {
		const result = await storeAvatar.save(cloneLoadout(draft));
		if (result.ok) {
			saveError = null;
			userEdited = false;
			return;
		}
		saveError = result.code;
		if (result.code === "not_owned" || result.code === "swatch_not_owned") {
			await storeShop.fetchMine?.();
		}
	}

	function revert(): void {
		userEdited = false;
		draft = cloneLoadout(saved);
		selected = null;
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
			loadout={draft}
			onselect={() => selectItem(item)}
		/>
	{/each}
{/snippet}

<div class="customisation-screen" style:background-color={HOME_BACKGROUND_HINT_CSS}>
	<ShopBackdrop dim={0.45} />

	<header class="customisation-header">
		{#if !guest}
			{#if dirty}
				<button type="button" class="btn-secondary" onclick={revert}>{discardLabel}</button>
			{/if}
			<button type="button" class="btn" onclick={save}>{saveLabel}</button>
		{/if}
	</header>

	{#if !guest && saveFailure}
		<p class="customisation-error font-tiny" role="alert">{saveFailure}</p>
	{/if}

	<div class="customisation-shelf">
		<aside class="customisation-left">
			<nav class="customisation-categories" aria-label={categoriesLabel}>
				{#each AVATAR_CATEGORIES as category (category.id)}
					<button
						type="button"
						class="customisation-category pypx-thick"
						data-category={category.id}
						aria-current={activeCategory === category.id ? "page" : undefined}
						onclick={() => selectCategory(category.id)}
					>
						{label(category)}
					</button>
				{/each}
			</nav>
		</aside>

		<section
			class="customisation-content"
			aria-label={activeLabel}
			data-active-category={activeCategory}
		>
			<div class="customisation-content-header">
				<h2 class="customisation-section-title pypx-thick">{activeLabel}</h2>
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

			{#if globalForYou.length > 0}
				<CategoryRow label={forYouLabel} items={globalForYou} variant="for-you" showTitle>
					{@render itemTiles(globalForYou)}
				</CategoryRow>
			{/if}

			{#if activeAvatarCategory}
				<CategoryRow label={activeLabel} items={slotItems(activeAvatarCategory.slot)} {emptyLabel}>
					{@render itemTiles(slotItems(activeAvatarCategory.slot))}
				</CategoryRow>
			{/if}
		</section>

		<div class="customisation-right">
			<section
				class="customisation-preview"
				aria-label={previewLabel}
				data-preview-item={selected?.id ?? ""}
				data-preview-shape={draft.shape}
				data-preview-skin={draft.skin}
				data-preview-eyes={draft.slots.eyes?.item ?? ""}
				data-preview-head-top={draft.slots.head_top?.item ?? ""}
			>
				<AvatarStage loadout={draft} />
			</section>

			{#if selected !== null && showPalette}
				<div class="customisation-palette">
					{#if selected.slot === "shape"}
						<ColourRow
							regions={1}
							colours={[draft.skin]}
							palettes={catalogue.palettes}
							locked={lockedSwatches}
							{lockedLabel}
							paletteLabel={palettesLabel}
							{noneLabel}
							allowReset={false}
							regionLabels={[skinLabel]}
							label={skinLabel}
							onlocked={() => storeNavigation.goto("shop")}
							onpick={(_region, swatchId) => pickColour(0, swatchId)}
						/>
					{:else}
						<ColourRow
							regions={selectedRegions}
							colours={selectedColours}
							palettes={catalogue.palettes}
							locked={lockedSwatches}
							{lockedLabel}
							paletteLabel={palettesLabel}
							{noneLabel}
							regionLabels={selectedRegionLabels}
							label={coloursLabel}
							skinFirst={selected.slot === "motif"}
							{skinHex}
							{skinLabel}
							onlocked={() => storeNavigation.goto("shop")}
							onpick={(region, swatchId) => pickColour(region, swatchId)}
						/>
					{/if}
				</div>
			{/if}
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

	.customisation-header,
	.customisation-error {
		position: relative;
		z-index: 1;
	}

	.customisation-header {
		display: flex;
		align-items: center;
		justify-content: flex-end;
		gap: 1rem;
		margin-bottom: 1rem;
	}

	.customisation-error {
		margin: 0 0 1rem;
		color: var(--danger, #ff6b6b);
		text-align: right;
	}

	.customisation-shelf {
		position: relative;
		z-index: 1;
		display: grid;
		grid-template-columns: minmax(13rem, 17rem) minmax(0, 1fr) minmax(18rem, 0.85fr);
		grid-template-areas: "left content right";
		gap: 1rem;
		align-items: start;
	}

	.customisation-left {
		grid-area: left;
		position: sticky;
		top: 0;
		display: flex;
		flex-direction: column;
		gap: 1rem;
		padding: 0.75rem;
		border: 2px solid var(--border);
		background: color-mix(in srgb, var(--surface-deep) 82%, transparent);
	}

	.customisation-content {
		grid-area: content;
	}

	.customisation-right {
		grid-area: right;
		display: flex;
		flex-direction: column;
		gap: 1rem;
		min-width: 0;
	}

	.customisation-palette {
		padding: 0.75rem;
		border: 2px solid var(--border);
		background: color-mix(in srgb, var(--surface-deep) 82%, transparent);
	}

	.customisation-section-title {
		margin: 0;
		color: var(--text-h);
		font-size: var(--text-small);
		letter-spacing: 0.06em;
		text-transform: uppercase;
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

	@media (max-width: 1200px) {
		.customisation-shelf {
			grid-template-columns: minmax(13rem, 17rem) minmax(0, 1fr);
			grid-template-areas:
				"left content"
				"left right";
		}
	}

	@media (max-width: 900px) {
		.customisation-shelf {
			grid-template-columns: minmax(0, 1fr);
			grid-template-areas:
				"left"
				"content"
				"right";
		}

		.customisation-left {
			position: static;
		}
	}
</style>
