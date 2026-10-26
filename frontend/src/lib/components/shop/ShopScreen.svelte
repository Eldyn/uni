<!-- The Shop screen. The Home feed shows the hero row, the type tiles and the
     shelf rows; every other feed, a type tile or a See all opens one titled
     grid with the rarity and name filters above it. The detail panels sit over
     the top. It reads the catalogue and the mock economy. The balance lives in
     the TopBar's chip; the screen keeps a local copy only to dress the detail
     panels. -->
<script lang="ts">
	import { getCatalogue } from "$lib/avatar/catalogue";
	import { itemPreviewLoadout, storefrontBase } from "$lib/avatar/previewLoadout";
	import { onMount, tick } from "svelte";
	import { isSwatchBuyable } from "$lib/shop/shopBackend";
	import { compareRarity, paletteRarity } from "$lib/shop/rarity";
	import { getRuleCatalogue, isRuleSetAvailable } from "$lib/shop/rules";
	import type { RuleSetItem } from "$lib/shop/rules";
	import type { BuyFailure } from "$lib/shop/shopBackend";
	import type { CatalogueItem, Loadout, Palette, Rarity, Swatch } from "$lib/avatar/types";
	import { SHOP_TYPES, SHOP_TYPE_META } from "$lib/shop/itemTypes";
	import type { ShopType } from "$lib/shop/itemTypes";
	import {
		buildFeedItems,
		buildHeroItems,
		buildHomeRows,
		buildTypeItems,
		shopVisibleItems
	} from "$lib/shop/shopRows";
	import type { ShelfRowSpec, ShelfRowTitle } from "$lib/shop/shopRows";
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
	import type { ShopRarityFilter } from "$components/shop/ShopFilters.svelte";
	import PurchaseModal from "$components/shop/PurchaseModal.svelte";
	import ShopBackdrop from "$components/shop/ShopBackdrop.svelte";
	import AvatarStage from "$components/shop/AvatarStage.svelte";
	import { HOME_BACKGROUND_HINT_CSS } from "$lib/shaders/homePalette";
	import ShopHome from "$components/shop/ShopHome.svelte";
	import FeedGrid from "$components/shop/FeedGrid.svelte";
	import PaletteCard from "$components/shop/PaletteCard.svelte";
	import PaletteDetail from "$components/shop/PaletteDetail.svelte";
	import RuleSetCard from "$components/shop/RuleSetCard.svelte";

	/** An entry the purchase modal opens: an avatar/cosmetic item or a rule set. */
	type ShopEntry = CatalogueItem | RuleSetItem;

	/** One card in a feed grid: a shop entry or a paid palette. */
	type GridEntry = ShopEntry | Palette;

	function isRuleSetItem(entry: GridEntry): entry is RuleSetItem {
		return "mods" in entry;
	}

	function isPalette(entry: GridEntry): entry is Palette {
		return "swatches" in entry;
	}

	/** The hero row: one large tile plus up to four small ones. */
	const HERO_COUNT = 5;

	/** Cards per home shelf row; See all opens the rest. */
	const ROW_LIMIT = 12;

	const FEED_TITLE_FALLBACKS: Record<ShopFeed, string> = {
		home: "Home",
		new: "New",
		popular: "Popular",
		sale: "Sale",
		cheapest: "Cheapest",
		wishlist: "Wishlist"
	};

	const catalogue = getCatalogue();
	const ruleCatalogue = getRuleCatalogue();
	// INFO: one "now" for the whole mount, so an item does not vanish mid-browse.
	const nowMs = Date.now();
	const locale = $derived(storeI18n.locale);
	const guest = $derived(storeAuth.isGuest);

	let balance = $state(storeShop.balance);
	let owned = $state<Set<string>>(new Set(storeShop.owned));
	/** True once the account's session was rejected, so the screen hands off to login. */
	let needsLogin = $state(false);

	/** The type a tile or a type row's See all opened; null shows the feed. */
	let typeFeed = $state<ShopType | null>(null);
	/** The themed row whose See all is open; null shows the feed. */
	let themeRowId = $state<string | null>(null);

	/** Grid filters: they apply to every grid view, not only the type ones. */
	let rarity = $state<ShopRarityFilter>("all");
	let query = $state("");
	let selected = $state<ShopEntry | null>(null);
	let selectedPalette = $state<Palette | null>(null);
	let buyError = $state<BuyFailure | null>(null);
	/** True while a purchase request is in flight, so CONFIRM cannot double-fire. */
	let buying = $state(false);
	let mainEl: HTMLElement | undefined = $state();
	/** The entry that opened a panel, so closing it can return focus. */
	let triggerId = $state<string | null>(null);
	let triggerEl: HTMLElement | null = null;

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

	/** Every catalogue item the shop may list: for sale now, or owned. */
	const visible = $derived(shopVisibleItems(catalogue.items, owned, nowMs));
	const popularOrder = $derived(storeShop.popular.map((entry) => entry.item));

	const heroItems = $derived(buildHeroItems(catalogue, visible, HERO_COUNT));
	const homeRows = $derived(
		buildHomeRows({ catalogue, visible, popularOrder, nowMs, perRow: ROW_LIMIT })
	);
	/** Every type has a tile; Rules only once a rule set is for sale. */
	const shopTypes = $derived(
		SHOP_TYPES.filter((type) => type !== "rules" || visibleRuleItems.length > 0)
	);

	const feed = $derived(storeShopSpace.feed);
	/** True while a type tile or a See all grid sits over the current feed. */
	const drilledIn = $derived(typeFeed !== null || themeRowId !== null);
	const showHome = $derived(feed === "home" && !drilledIn);

	const previewLabel = $derived(shopItemText("shop_preview", "Preview", locale));
	const emptyLabel = $derived(shopItemText("shop_empty_slot", "Nothing here yet.", locale));
	const noResultsLabel = $derived(shopItemText("shop_no_results", "No items match.", locale));

	function rowTitle(title: ShelfRowTitle): string {
		return title.kind === "message" ? shopItemText(title.key, title.fallback, locale) : title.text;
	}

	/** The open themed row with every item, not only the shelf's first few. */
	const themeRow = $derived.by(() => {
		if (themeRowId === null) return null;
		const rows = buildHomeRows({
			catalogue,
			visible,
			popularOrder,
			nowMs,
			perRow: Number.POSITIVE_INFINITY
		});
		return rows.find((row) => row.id === themeRowId) ?? null;
	});

	const gridTitle = $derived.by(() => {
		if (typeFeed !== null) {
			const meta = SHOP_TYPE_META[typeFeed];
			return shopItemText(meta.labelKey, meta.fallback, locale);
		}
		if (themeRow !== null) return rowTitle(themeRow.title);
		return shopItemText(`shop_feed_${feed}`, FEED_TITLE_FALLBACKS[feed], locale);
	});

	/** The grid's items and rule sets before the toolbar filters, in view order. */
	const gridSource = $derived.by((): ShopEntry[] => {
		if (typeFeed === "rules") return visibleRuleItems;
		if (typeFeed !== null) return buildTypeItems(typeFeed, visible);
		if (themeRowId !== null) return themeRow?.items ?? [];
		return buildFeedItems(feed, {
			visible,
			popularOrder,
			wishlist: storeShop.wishlist,
			nowMs
		});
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

	/** Palettes are character colours, so they shelf after the Avatar items. */
	const paletteShelf = $derived(typeFeed === "avatar" ? paletteCards : []);

	/** The grid's cards after the toolbar's rarity and name filters. */
	const gridEntries = $derived<GridEntry[]>([
		...gridSource.filter((item) => matchesRarity(item.rarity) && matchesQuery(itemName(item))),
		...paletteShelf.filter(
			(palette) => matchesRarity(paletteRarity(palette)) && matchesQuery(paletteName(palette))
		)
	]);

	const gridEmptyLabel = $derived(
		gridSource.length + paletteShelf.length > 0 ? noResultsLabel : emptyLabel
	);

	/**
	 * The one place a feed changes: it also closes an open type or themed
	 * grid and clears the filters, so a stale search cannot hide the new feed.
	 */
	function selectFeed(next: ShopFeed): void {
		typeFeed = null;
		themeRowId = null;
		rarity = "all";
		query = "";
		storeShopSpace.feed = next;
	}

	/** A drill-in unmounts Home, so focus moves to the new grid's title. */
	async function focusGridTitle(): Promise<void> {
		await tick();
		mainEl?.querySelector<HTMLElement>(".feed-title")?.focus();
	}

	/** Back from a type or themed grid shows Home; from a feed it leaves the Shop. */
	function goBack(): void {
		if (!drilledIn) {
			storeNavigation.back();
			return;
		}
		selectFeed("home");
		void focusHome();
	}

	/** Back on Home lands on the first shelf card, else the first type tile. */
	async function focusHome(): Promise<void> {
		await tick();
		const target =
			mainEl?.querySelector<HTMLElement>('[data-row-id] [data-item-id][tabindex="0"]') ??
			mainEl?.querySelector<HTMLElement>(".type-tile");
		target?.focus();
	}

	function openType(type: ShopType): void {
		themeRowId = null;
		typeFeed = type;
		void focusGridTitle();
	}

	function openRow(row: ShelfRowSpec): void {
		if (row.feed) {
			selectFeed(row.feed);
			void focusGridTitle();
		} else if (row.type) {
			openType(row.type);
		} else {
			typeFeed = null;
			themeRowId = row.id;
			void focusGridTitle();
		}
	}

	/** Remembers what opened a panel, so closing it can hand focus back. */
	function rememberTrigger(id: string): void {
		triggerId = id;
		const active = document.activeElement;
		triggerEl = active instanceof HTMLElement && mainEl?.contains(active) ? active : null;
	}

	async function returnFocus(): Promise<void> {
		const id = triggerId;
		// INFO: let the panel unmount before moving focus back to the shelf.
		await tick();
		if (triggerEl?.isConnected) {
			triggerEl.focus();
			return;
		}
		const cards = [...(mainEl?.querySelectorAll<HTMLElement>("[data-item-id]") ?? [])];
		cards.find((entry) => entry.dataset.itemId === id)?.focus();
	}

	function openDetail(item: ShopEntry): void {
		rememberTrigger(item.id);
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
		await returnFocus();
	}

	function openPalette(palette: Palette): void {
		rememberTrigger(palette.id);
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
		await returnFocus();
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
			// INFO: a fresh Set, so the cards' OWNED ribbons re-render.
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
				return drilledIn ? null : storeShopSpace.feed;
			},
			onSelect: (id) => selectFeed(id as ShopFeed),
			onBack: goBack
		};
		return () => (storeNavContext.current = undefined);
	});
</script>

{#snippet marketCard(item: CatalogueItem, tabbable: boolean, showTypePlate: boolean)}
	<MarketplaceCard
		{item}
		owned={owned.has(item.id)}
		selected={tabbable}
		loadout={storefront}
		{nowMs}
		{showTypePlate}
		wishlisted={storeShop.wishlist.has(item.id)}
		wishlistCount={storeShop.wishlistCount(item.id)}
		showWishlist={!guest}
		onselect={() => openDetail(item)}
		ontoggle={() => toggleWishlist(item)}
	/>
{/snippet}

{#snippet homeCard(item: CatalogueItem, tabbable: boolean)}
	{@render marketCard(item, tabbable, true)}
{/snippet}

{#snippet gridCard(entry: GridEntry, tabbable: boolean)}
	{#if isPalette(entry)}
		<PaletteCard
			palette={entry}
			price={lowestPrice(entry)}
			selected={tabbable}
			onselect={() => openPalette(entry)}
		/>
	{:else if isRuleSetItem(entry)}
		<RuleSetCard
			item={entry}
			owned={owned.has(entry.id)}
			selected={tabbable}
			onselect={() => openDetail(entry)}
		/>
	{:else}
		{@render marketCard(entry, tabbable, typeFeed === null)}
	{/if}
{/snippet}

<div class="shop-screen" style:background-color={HOME_BACKGROUND_HINT_CSS}>
	<ShopBackdrop dim={0.15} />

	<div class="shop-layout">
		<main class="shop-main" bind:this={mainEl} data-shop-view={showHome ? "home" : "grid"}>
			{#if showHome}
				<ShopHome
					rows={homeRows}
					{heroItems}
					types={shopTypes}
					loadout={heroLoadout}
					{owned}
					cardFor={homeCard}
					onhero={openDetail}
					ontype={openType}
					onseeall={openRow}
				/>
			{:else}
				<ShopFilters bind:rarity bind:query showSort={false} />
				<FeedGrid title={gridTitle} items={gridEntries} card={gridCard} empty={gridEmptyLabel} />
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
		grid-template-columns: minmax(0, 1fr) minmax(14rem, 18rem);
		gap: 1rem;
		align-items: start;
	}

	.shop-main {
		display: flex;
		flex-direction: column;
		gap: 1rem;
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

	@media (max-width: 900px) {
		.shop-layout {
			grid-template-columns: minmax(0, 1fr);
		}

		.shop-preview {
			position: static;
			min-height: 18rem;
		}
	}
</style>
