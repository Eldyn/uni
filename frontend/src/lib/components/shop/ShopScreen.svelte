<!-- The Shop screen: a marketplace shell with a secondary sidebar, a hero row, a
     section tab row, three category tiles and the shelf, with the detail panels
     over the top. It reads the catalogue and the mock economy. The balance lives
     in the TopBar's chip; the screen keeps a local copy only to dress the detail
     panels. -->
<script lang="ts">
	import { getCatalogue } from "$lib/avatar/catalogue";
	import { itemPreviewLoadout, storefrontBase } from "$lib/avatar/previewLoadout";
	import { onMount, tick } from "svelte";
	import { isBuyableNow, isSwatchBuyable } from "$lib/shop/shopBackend";
	import { compareRarity, paletteRarity } from "$lib/shop/rarity";
	import { getRuleCatalogue, isRuleSetAvailable } from "$lib/shop/rules";
	import type { RuleSetItem } from "$lib/shop/rules";
	import type { BuyFailure } from "$lib/shop/shopBackend";
	import type {
		AvatarSlot,
		CatalogueItem,
		Loadout,
		Palette,
		Rarity,
		Swatch
	} from "$lib/avatar/types";
	import { storeShop } from "$lib/stores/shop.svelte";
	import { storeAuth } from "$stores/auth.svelte";
	import { storeAvatar } from "$stores/avatar.svelte";
	import { storeI18n } from "$stores/i18n.svelte";
	import { storeNavigation } from "$stores/navigation.svelte";
	import { storeNavContext } from "$stores/navContext.svelte";
	import { storeShopSpace } from "$stores/shopSpace.svelte";
	import type { ShopFeed } from "$stores/shopSpace.svelte";
	import { shopNavItems } from "$lib/shop/navItems";
	import { itemLabelKey, shopItemText } from "$components/shop/ItemCard.svelte";
	import MarketplaceCard from "$components/shop/MarketplaceCard.svelte";
	import ShopFilters from "$components/shop/ShopFilters.svelte";
	import type { ShopRarityFilter, ShopSort } from "$components/shop/ShopFilters.svelte";
	import PurchaseModal from "$components/shop/PurchaseModal.svelte";
	import ShopBackdrop from "$components/shop/ShopBackdrop.svelte";
	import AvatarStage from "$components/shop/AvatarStage.svelte";
	import { HOME_BACKGROUND_HINT_CSS } from "$lib/shaders/homePalette";
	import ShopSidebar from "$components/shop/ShopSidebar.svelte";
	import ShopHero from "$components/shop/ShopHero.svelte";
	import CategoryTile from "$components/shop/CategoryTile.svelte";
	import SlotTabs from "$components/shop/SlotTabs.svelte";
	import PaletteCard from "$components/shop/PaletteCard.svelte";
	import PaletteDetail from "$components/shop/PaletteDetail.svelte";
	import RuleSetCard from "$components/shop/RuleSetCard.svelte";

	/** The marketplace sections: curated shelves, then the catalogue's groups. */
	type ShopSection =
		"featured" | "popular" | "new" | "wishlist" | "character" | "table" | "collections" | "rules";

	type ShopCategory = "character" | "table" | "collections";

	/** A shelf entry: an avatar/cosmetic item or a rule-set item. */
	type ShopEntry = CatalogueItem | RuleSetItem;

	function isRuleSetItem(entry: ShopEntry): entry is RuleSetItem {
		return "mods" in entry;
	}

	interface SectionDef {
		id: ShopSection;
		key: string;
		fallback: string;
	}

	const SECTION_DEFS: SectionDef[] = [
		{ id: "featured", key: "shop_nav_featured", fallback: "Featured" },
		{ id: "popular", key: "shop_nav_popular", fallback: "Popular" },
		{ id: "new", key: "shop_nav_new", fallback: "New" },
		{ id: "wishlist", key: "shop_nav_wishlist", fallback: "Wishlist" },
		{ id: "character", key: "shop_nav_character", fallback: "Character" },
		{ id: "table", key: "shop_nav_table", fallback: "Table" },
		{ id: "collections", key: "shop_nav_collections", fallback: "Collections" },
		{ id: "rules", key: "shop_nav_rules", fallback: "Rules" }
	];

	/** The hero row: one large tile plus a 2x2 grid of small ones. */
	const HERO_COUNT = 5;

	/** Shelf cards per row at the widest breakpoint; the vertical arrow keys step a row. */
	const COLUMNS = 6;

	const CHARACTER_SLOTS: ReadonlySet<AvatarSlot> = new Set([
		"shape",
		"eyes",
		"mouth",
		"head_top",
		"mask",
		"bodywear",
		"motif"
	]);
	const TABLE_SLOTS: ReadonlySet<AvatarSlot> = new Set(["card_face", "card_back", "playmat"]);

	const CATEGORY_TILES: Array<{ id: ShopCategory; art: string; sprite: boolean }> = [
		{ id: "character", art: "/assets/base_player_strip.png", sprite: true },
		{ id: "table", art: "/assets/playmat.png", sprite: false },
		{ id: "collections", art: "/assets/avatar/set/uni_set_astronaut.png", sprite: true }
	];

	const catalogue = getCatalogue();
	const ruleCatalogue = getRuleCatalogue();
	// INFO: one "now" for the whole mount, so an item does not vanish mid-browse.
	const nowMs = Date.now();
	const locale = $derived(storeI18n.locale);
	const guest = $derived(storeAuth.isGuest);

	let balance = $state(storeShop.balance);
	let owned = $state<ReadonlySet<string>>(storeShop.owned);
	/** True once the account's session was rejected, so the screen hands off to login. */
	let needsLogin = $state(false);

	let section = $state<ShopSection>("featured");
	/** Shelf filters: they apply to every section, not only the catalogue ones. */
	let rarity = $state<ShopRarityFilter>("all");
	let query = $state("");
	let sort = $state<ShopSort>("popular");
	let selected = $state<ShopEntry | null>(null);
	let selectedPalette = $state<Palette | null>(null);
	let buyError = $state<BuyFailure | null>(null);
	/** True while a purchase request is in flight, so CONFIRM cannot double-fire. */
	let buying = $state(false);
	let focusedCard = $state(0);
	let gridEl: HTMLDivElement | undefined = $state();
	/** The card that opened the drawer, so closing it can return focus. */
	let triggerId = $state<string | null>(null);

	/** The frozen storefront base: the display body with the saved decoration. */
	const storefront = storefrontBase(storeAvatar.loadout);

	/** The live stage look: the storefront base plus the item being tried. */
	let previewLoadout = $state<Loadout>(storefrontPreview());
	/** The item shown on the stage, or null for the bare base. */
	let previewItemId = $state<string | null>(null);

	/** A fresh copy of the base, so the stage can never write through to it. */
	function storefrontPreview(): Loadout {
		return {
			shape: storefront.shape,
			skin: storefront.skin,
			slots: { ...storefront.slots }
		};
	}

	/** Rule sets the shop may list, in catalogue order. */
	const visibleRuleItems = $derived(
		[...ruleCatalogue.items]
			.filter(
				(item) => item.starter !== true && item.hidden !== true && isRuleSetAvailable(item, nowMs)
			)
			.sort((a, b) => a.order - b.order)
	);

	const sectionLinks = $derived(
		SECTION_DEFS.filter((def) => def.id !== "rules" || visibleRuleItems.length > 0).map((def) => ({
			id: def.id,
			label: shopItemText(def.key, def.fallback, locale)
		}))
	);
	const tabsLabel = $derived(shopItemText("shop_tabs_label", "Shop categories", locale));
	const gridLabel = $derived(shopItemText("shop_grid_label", "Shop items", locale));
	const previewLabel = $derived(shopItemText("shop_preview", "Preview", locale));
	const emptyLabel = $derived(shopItemText("shop_empty_slot", "Nothing here yet.", locale));

	const tabs = $derived(sectionLinks.map((link) => ({ id: link.id, label: link.label })));

	function categoryLabel(id: ShopCategory): string {
		return sectionLinks.find((link) => link.id === id)?.label ?? id;
	}

	/** Every item for sale now, plus every owned item, in catalogue order. */
	const catalogueOrderItems = $derived(
		catalogue.items.filter((item) => isBuyableNow(item, nowMs) || owned.has(item.id))
	);

	/** The same items, lowest rarity first. The shelves read this by default. */
	const baseItems = $derived(
		[...catalogueOrderItems].sort((a, b) => compareRarity(a.rarity, b.rarity))
	);

	/** The section's buyable-now items, plus every owned item, as OWNED. */
	const sectionItems = $derived.by(() => {
		switch (section) {
			case "featured": {
				const featuredIds = new Set(catalogue.curation.hero);
				return baseItems.filter((item) => featuredIds.has(item.id));
			}
			case "popular": {
				const order = new Map(storeShop.popular.map((entry, index) => [entry.item, index]));
				// INFO: an empty popular shelf falls back to the catalogue's order.
				if (order.size === 0) return catalogueOrderItems;
				return [...catalogueOrderItems].sort(
					(a, b) => (order.get(a.id) ?? Infinity) - (order.get(b.id) ?? Infinity)
				);
			}
			case "new":
				return catalogueOrderItems.filter((item) => item.starter !== true);
			case "wishlist": {
				const wanted = storeShop.wishlist;
				return baseItems.filter((item) => wanted.has(item.id));
			}
			case "character":
				return baseItems.filter((item) => CHARACTER_SLOTS.has(item.slot));
			case "table":
				return baseItems.filter((item) => TABLE_SLOTS.has(item.slot));
			case "collections":
				return baseItems.filter((item) => item.slot === "set");
			case "rules":
				return visibleRuleItems;
		}
	});

	/** The shelf name shown to the viewer: its localized label, else the id. */
	function itemName(item: ShopEntry): string {
		const fallback = isRuleSetItem(item) ? item.name : item.id;
		return shopItemText(itemLabelKey(item.id), fallback, locale);
	}

	function paletteName(palette: Palette): string {
		return shopItemText(`shop_palette_${palette.id.replaceAll(":", "_")}`, palette.name, locale);
	}

	function matchesQuery(name: string): boolean {
		const needle = query.trim().toLocaleLowerCase(locale);
		return needle.length === 0 || name.toLocaleLowerCase(locale).includes(needle);
	}

	function matchesRarity(value: Rarity): boolean {
		return rarity === "all" || value === rarity;
	}

	/** The section's items after the toolbar's rarity and name filters. */
	const filteredItems = $derived(
		sectionItems.filter((item) => matchesRarity(item.rarity) && matchesQuery(itemName(item)))
	);

	/** The filtered items in the chosen sort order. */
	const visibleItems = $derived.by(() => {
		const list = filteredItems;
		switch (sort) {
			case "popular": {
				const order = new Map(storeShop.popular.map((entry, index) => [entry.item, index]));
				return [...list].sort(
					(a, b) => (order.get(a.id) ?? Infinity) - (order.get(b.id) ?? Infinity)
				);
			}
			case "wishlist":
				return [...list].sort(
					(a, b) => storeShop.wishlistCount(b.id) - storeShop.wishlistCount(a.id)
				);
			case "price":
				return [...list].sort((a, b) => a.price - b.price);
			case "name":
				return [...list].sort((a, b) => itemName(a).localeCompare(itemName(b), locale));
		}
	});

	/** Paid palettes with a swatch for sale or owned, lowest rarity first. */
	const paletteCards = $derived(
		catalogue.palettes
			.filter((palette) => palette.starter !== true)
			.filter((palette) =>
				palette.swatches.some(
					(swatch) => isSwatchBuyable({ swatch, palette }) || owned.has(swatch.id)
				)
			)
			.sort((a, b) => compareRarity(paletteRarity(a), paletteRarity(b)))
	);

	/** The lowest price still for sale, or null when nothing is left to buy. */
	function lowestPrice(palette: Palette): number | null {
		const prices = palette.swatches
			.filter((swatch) => isSwatchBuyable({ swatch, palette }) && !owned.has(swatch.id))
			.map((swatch) => swatch.price ?? 0);
		return prices.length > 0 ? Math.min(...prices) : null;
	}

	/** Palettes are character colours, so they shelf beside the avatar items. */
	const paletteShelf = $derived(section === "character" ? paletteCards : []);

	/** The character palettes after the same rarity and name filters. */
	const visiblePalettes = $derived(
		paletteShelf.filter(
			(palette) => matchesRarity(paletteRarity(palette)) && matchesQuery(paletteName(palette))
		)
	);

	const cardCount = $derived(visibleItems.length + visiblePalettes.length);
	const noResultsLabel = $derived(shopItemText("shop_no_results", "No items match.", locale));

	/** The hero row: featured first, then sets and collections, then the catalogue. */
	const heroItems = $derived.by(() => {
		const picked: CatalogueItem[] = [];
		const push = (item: CatalogueItem | undefined): void => {
			if (!item || picked.length >= HERO_COUNT) return;
			if (picked.some((entry) => entry.id === item.id)) return;
			picked.push(item);
		};

		for (const id of catalogue.curation.hero) {
			push(baseItems.find((item) => item.id === id));
		}
		for (const item of baseItems) {
			if (item.slot === "set" || TABLE_SLOTS.has(item.slot)) push(item);
		}
		for (const item of baseItems) {
			push(item);
		}
		return picked;
	});

	const leadHero = $derived(heroItems[0] ?? null);
	const smallHeroes = $derived(heroItems.slice(1, HERO_COUNT));

	function selectSection(id: string): void {
		section = id as ShopSection;
		focusedCard = 0;
	}

	function openDetail(item: ShopEntry): void {
		triggerId = item.id;
		selectedPalette = null;
		selected = item;
		buyError = null;
		buying = false;
		if (isRuleSetItem(item)) {
			previewLoadout = storefrontPreview();
			previewItemId = null;
		} else {
			previewLoadout = itemPreviewLoadout(item, storefront, owned.has(item.id));
			previewItemId = item.id;
		}
	}

	async function closeDetail(): Promise<void> {
		selected = null;
		buyError = null;
		buying = false;
		previewLoadout = storefrontPreview();
		previewItemId = null;
		const id = triggerId;
		// INFO: let the modal unmount before moving focus back to the grid.
		await tick();
		const card = [...(gridEl?.querySelectorAll<HTMLElement>("[data-item-id]") ?? [])].find(
			(entry) => entry.dataset.itemId === id
		);
		card?.focus();
	}

	function openPalette(palette: Palette): void {
		triggerId = palette.id;
		selected = null;
		selectedPalette = palette;
		buyError = null;
		buying = false;
		previewLoadout = storefrontPreview();
		previewItemId = null;
	}

	async function closePalette(): Promise<void> {
		selectedPalette = null;
		buyError = null;
		buying = false;
		previewLoadout = storefrontPreview();
		previewItemId = null;
		const id = triggerId;
		await tick();
		const card = [...(gridEl?.querySelectorAll<HTMLElement>("[data-item-id]") ?? [])].find(
			(entry) => entry.dataset.itemId === id
		);
		card?.focus();
	}

	async function buySwatch(swatch: Swatch): Promise<void> {
		const result = await storeShop.buy(swatch.id);
		if (result.ok) {
			balance = result.balance;
			owned = new Set(storeShop.owned);
			buyError = null;
		} else {
			buyError = result.reason;
		}
	}

	/** The hero art bakes the storefront avatar already wearing the item. */
	function heroLoadout(item: CatalogueItem): Loadout {
		return itemPreviewLoadout(item, storefront, owned.has(item.id));
	}

	/** The live stage wears the picked color as its skin. */
	function previewColour(swatchId: string): void {
		previewLoadout = { ...previewLoadout, skin: swatchId };
		buyError = null;
	}

	/** CONFIRM: buy the selected entry and close on success, else keep the reason. */
	async function confirmPurchase(): Promise<void> {
		const item = selected;
		if (!item || buying) return;

		buying = true;
		const result = await storeShop.buy(item.id);
		buying = false;

		if (result.ok) {
			balance = result.balance;
			// INFO: a fresh Set, so the grid's OWNED ribbons re-render.
			owned = new Set(storeShop.owned);
			buyError = null;
			await closeDetail();
		} else {
			buyError = result.reason;
		}
	}

	async function registerFromShop(): Promise<void> {
		await closeDetail();
		storeNavigation.gotoAuth("register");
	}

	/** The card's wishlist control; the store updates optimistically. */
	function toggleWishlist(item: CatalogueItem): void {
		void storeShop.toggleWishlist(item.id);
	}

	onMount(async () => {
		if (guest) return;
		await storeShop.fetchMine?.();
		balance = storeShop.balance;
		owned = new Set(storeShop.owned);
		needsLogin = storeShop.needsLogin === true;
		void storeShop.fetchWishlist();
		void storeShop.fetchPopular(7);
	});

	$effect(() => {
		// INFO: an expired session goes to the login flow, not a blank shop.
		if (needsLogin) storeNavigation.gotoAuth("login");
	});

	$effect(() => {
		storeShopSpace.remember("shop");
		storeNavContext.current = {
			items: shopNavItems(locale),
			// INFO: a getter, so picking a feed restyles the nav without
			// re-registering the whole context.
			get activeId() {
				return storeShopSpace.feed;
			},
			onSelect: (id) => (storeShopSpace.feed = id as ShopFeed),
			onBack: () => storeNavigation.back()
		};
		return () => (storeNavContext.current = undefined);
	});

	function focusCard(index: number): void {
		const cards = gridEl?.querySelectorAll<HTMLElement>("[data-item-id]");
		if (!cards || cards.length === 0) return;
		const next = (index + cards.length) % cards.length;
		focusedCard = next;
		cards[next]?.focus();
	}

	function handleGridFocus(event: FocusEvent): void {
		const cards = gridEl?.querySelectorAll<HTMLElement>("[data-item-id]");
		if (!cards) return;
		const index = [...cards].indexOf(event.target as HTMLElement);
		if (index >= 0) focusedCard = index;
	}

	function handleGridKeydown(event: KeyboardEvent): void {
		switch (event.key) {
			case "ArrowRight":
				event.preventDefault();
				focusCard(focusedCard + 1);
				break;
			case "ArrowLeft":
				event.preventDefault();
				focusCard(focusedCard - 1);
				break;
			case "ArrowDown":
				event.preventDefault();
				focusCard(focusedCard + COLUMNS);
				break;
			case "ArrowUp":
				event.preventDefault();
				focusCard(focusedCard - COLUMNS);
				break;
			case "Home":
				event.preventDefault();
				focusCard(0);
				break;
			case "End":
				event.preventDefault();
				focusCard(cardCount - 1);
				break;
		}
	}
</script>

<div class="shop-screen" style:background-color={HOME_BACKGROUND_HINT_CSS}>
	<ShopBackdrop dim={0.15} />

	<div class="shop-layout">
		<div class="shop-sidebar-slot">
			<ShopSidebar
				active={section}
				onselect={selectSection}
				label={tabsLabel}
				links={sectionLinks}
			/>
		</div>

		<main class="shop-main">
			{#if heroItems.length > 0}
				<div class="shop-hero-row">
					{#if leadHero}
						<ShopHero
							item={leadHero}
							size="large"
							owned={owned.has(leadHero.id)}
							loadout={heroLoadout(leadHero)}
							onselect={() => openDetail(leadHero)}
						/>
					{/if}
					<div class="shop-hero-grid">
						{#each smallHeroes as hero (hero.id)}
							<ShopHero
								item={hero}
								size="small"
								owned={owned.has(hero.id)}
								loadout={heroLoadout(hero)}
								onselect={() => openDetail(hero)}
							/>
						{/each}
					</div>
				</div>
			{/if}

			<SlotTabs {tabs} active={section} onselect={selectSection} label={tabsLabel} />

			<div class="shop-categories">
				{#each CATEGORY_TILES as tile (tile.id)}
					<CategoryTile
						category={tile.id}
						label={categoryLabel(tile.id)}
						art={tile.art}
						sprite={tile.sprite}
						onselect={() => selectSection(tile.id)}
					/>
				{/each}
			</div>

			<ShopFilters bind:rarity bind:query bind:sort />

			{#if cardCount > 0}
				<div
					class="shop-grid"
					role="grid"
					tabindex="-1"
					aria-label={gridLabel}
					bind:this={gridEl}
					onfocusin={handleGridFocus}
					onkeydown={handleGridKeydown}
				>
					{#each visibleItems as item, index (item.id)}
						{#if isRuleSetItem(item)}
							<RuleSetCard
								{item}
								owned={owned.has(item.id)}
								selected={index === focusedCard}
								onselect={() => openDetail(item)}
							/>
						{:else}
							<MarketplaceCard
								{item}
								owned={owned.has(item.id)}
								selected={index === focusedCard}
								loadout={storefront}
								wishlisted={storeShop.wishlist.has(item.id)}
								wishlistCount={storeShop.wishlistCount(item.id)}
								showWishlist={!guest}
								onselect={() => openDetail(item)}
								ontoggle={() => toggleWishlist(item)}
							/>
						{/if}
					{/each}
					{#each visiblePalettes as palette, index (palette.id)}
						<PaletteCard
							{palette}
							price={lowestPrice(palette)}
							selected={visibleItems.length + index === focusedCard}
							onselect={() => openPalette(palette)}
						/>
					{/each}
				</div>
			{:else}
				<p class="shop-empty font-tiny">
					{sectionItems.length + paletteShelf.length > 0 ? noResultsLabel : emptyLabel}
				</p>
			{/if}
		</main>

		<aside
			class="shop-preview"
			aria-label={previewLabel}
			data-preview-item={previewItemId ?? ""}
			data-preview-shape={previewLoadout.shape}
			data-preview-skin={previewLoadout.skin}
			data-preview-eyes={previewLoadout.slots.eyes?.item ?? ""}
			data-preview-head-top={previewLoadout.slots.head_top?.item ?? ""}
		>
			<AvatarStage loadout={previewLoadout} />
		</aside>
	</div>

	{#if selected}
		<PurchaseModal
			item={selected}
			owned={owned.has(selected.id)}
			{balance}
			{guest}
			loadout={storefront}
			pending={buying}
			onconfirm={confirmPurchase}
			oncancel={closeDetail}
			onregister={registerFromShop}
			error={buyError}
		/>
	{/if}

	{#if selectedPalette}
		<PaletteDetail
			palette={selectedPalette}
			{owned}
			{balance}
			{guest}
			loadout={storefront}
			onbuy={(swatch) => void buySwatch(swatch)}
			onpreview={previewColour}
			onclose={closePalette}
			error={buyError}
		/>
	{/if}
</div>

<style>
	.shop-screen {
		position: relative;
		display: flex;
		flex-direction: column;
		gap: 1rem;
		/* Fill the shell's main pane and scroll inside it, so the backdrop and
		   the shelves never spill past the TopBar/NavBar chrome. */
		height: 100%;
		min-height: 0;
		overflow-y: auto;
		padding: 1rem;
	}

	.shop-layout {
		position: relative;
		z-index: 1;
		display: grid;
		grid-template-columns: 3.5rem minmax(0, 1fr) minmax(14rem, 18rem);
		gap: 1rem;
		align-items: start;
	}

	.shop-sidebar-slot {
		min-width: 0;
	}

	.shop-preview {
		position: sticky;
		top: 0.5rem;
		display: flex;
		flex-direction: column;
		min-width: 0;
		min-height: clamp(16rem, 42vh, 30rem);
		overflow: hidden;
		border: 2px solid var(--border);
		background: color-mix(in srgb, var(--surface-deep) 82%, transparent);
	}

	.shop-main {
		display: flex;
		flex-direction: column;
		gap: 1rem;
		min-width: 0;
	}

	.shop-hero-row {
		display: grid;
		grid-template-columns: minmax(0, 2fr) minmax(0, 1fr);
		gap: 0.75rem;
		align-items: stretch;
	}

	.shop-hero-grid {
		display: grid;
		grid-template-columns: repeat(2, minmax(0, 1fr));
		grid-template-rows: repeat(2, minmax(0, 1fr));
		gap: 0.5rem;
	}

	.shop-categories {
		display: grid;
		grid-template-columns: repeat(3, minmax(0, 1fr));
		gap: 0.75rem;
	}

	.shop-grid {
		display: grid;
		grid-template-columns: repeat(6, minmax(0, 1fr));
		gap: 0.75rem;
	}

	.shop-empty {
		position: relative;
		z-index: 1;
		margin: 0;
		padding: 2rem 1rem;
		text-align: center;
		color: var(--text);
	}

	@media (max-width: 1200px) {
		.shop-grid {
			grid-template-columns: repeat(4, minmax(0, 1fr));
		}
	}

	@media (max-width: 900px) {
		.shop-layout {
			grid-template-columns: minmax(0, 1fr);
		}

		.shop-sidebar-slot {
			display: none;
		}

		.shop-preview {
			position: static;
			min-height: 18rem;
		}

		.shop-hero-row {
			grid-template-columns: minmax(0, 1fr);
		}

		.shop-categories {
			grid-template-columns: repeat(2, minmax(0, 1fr));
		}

		.shop-grid {
			grid-template-columns: repeat(3, minmax(0, 1fr));
		}
	}

	@media (max-width: 600px) {
		.shop-categories {
			grid-template-columns: minmax(0, 1fr);
		}
	}
</style>
