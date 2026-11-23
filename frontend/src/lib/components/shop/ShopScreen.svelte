<!-- The Shop screen. The Home feed shows the hero row, the type tiles and the
     shelf rows; every other feed, a type tile or a See all opens one titled
     grid with the rarity and name filters above it. A card opens the item view
     (or a palette card the palette view) in place of the feed; their Buy opens
     the purchase modal over the top. It reads the catalogue and the mock
     economy. The balance lives in the TopBar's chip; the screen keeps a local
     copy only to dress the modals. -->
<script lang="ts">
	import { serverNow } from "$lib/content/serverClock";
	import { getCatalogue } from "$lib/avatar/catalogue";
	import { itemPreviewLoadout, storefrontBase } from "$lib/avatar/previewLoadout";
	import { onMount, tick } from "svelte";
	import { isPaletteBuyable, isPaletteOwned, palettePrice } from "$lib/avatar/palettes";
	import { compareRarity, paletteRarity } from "$lib/shop/rarity";
	import { getRuleCatalogue, isRuleSetAvailable } from "$lib/shop/rules";
	import type { RuleSetItem } from "$lib/shop/rules";
	import type { BuyFailure } from "$lib/shop/shopBackend";
	import type { CatalogueItem, Loadout, Palette, Rarity } from "$lib/avatar/types";
	import { SHOP_TYPE_META } from "$lib/shop/itemTypes";
	import type { ShopType } from "$lib/shop/itemTypes";
	import {
		buildFeedItems,
		buildHeroEntries,
		buildHomeRows,
		buildTypeItems,
		listedShopTypes,
		shopVisibleItems
	} from "$lib/shop/shopRows";
	import type { HeroEntry, HomeRowSpec, ShelfRowTitle } from "$lib/shop/shopRows";
	import { storeShop } from "$lib/stores/shop.svelte";
	import { storeAuth } from "$stores/auth.svelte";
	import { storeAvatar } from "$stores/avatar.svelte";
	import { storeI18n } from "$stores/i18n.svelte";
	import { storeNavigation } from "$stores/navigation.svelte";
	import { storeNavContext } from "$stores/navContext.svelte";
	import { storeShopSpace } from "$stores/shopSpace.svelte";
	import type { ShopFeed } from "$stores/shopSpace.svelte";
	import { GET_BLANKS_NAV_ID, shopNavItems } from "$lib/shop/navItems";
	import { storeBlanks } from "$stores/blanks.svelte";
	import { itemLabelKey, shopItemText } from "$components/shop/ItemCard.svelte";
	import MarketplaceCard from "$components/shop/MarketplaceCard.svelte";
	import ShopFilters from "$components/shop/ShopFilters.svelte";
	import ShopSearchOverlay from "$components/shop/ShopSearchOverlay.svelte";
	import type { ShopRarityFilter } from "$components/shop/ShopFilters.svelte";
	import { matchesQuery, searchEntries } from "$lib/shop/shopSearch";
	import type { SearchEntry, ShopSort } from "$lib/shop/shopSearch";
	import PurchaseModal from "$components/shop/PurchaseModal.svelte";
	import ShopBackdrop from "$components/shop/ShopBackdrop.svelte";
	import ItemView from "$components/shop/ItemView.svelte";
	import { HOME_BACKGROUND_BASE_CSS } from "$lib/shaders/homePalette";
	import ShopHome from "$components/shop/ShopHome.svelte";
	import FeedGrid from "$components/shop/FeedGrid.svelte";
	import PaletteCard from "$components/shop/PaletteCard.svelte";
	import PaletteView from "$components/shop/PaletteView.svelte";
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
	const nowMs = serverNow();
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
	/** Only the type grids sort; every feed keeps its own order. */
	let sort = $state<ShopSort>("popular");
	/** The entry the item view shows in place of the feed, or null. */
	let itemView = $state<ShopEntry | null>(null);
	type ScrollMark = { element: HTMLElement; top: number };
	/** The list's scroll offsets from before the item view opened. */
	let listScroll: ScrollMark[] = [];
	/** The entry the purchase modal confirms, over the item view. */
	let confirming = $state<ShopEntry | null>(null);
	/** The palette the palette view shows in place of the feed, or null. */
	let paletteView = $state<Palette | null>(null);
	/** The palette the purchase modal confirms, over the palette view. */
	let confirmingPalette = $state<Palette | null>(null);
	let buyError = $state<BuyFailure | null>(null);
	let changedPrice = $state(0);
	const priceOverride = $derived(buyError === "price_changed" ? changedPrice : null);
	/** True while a purchase request is in flight, so CONFIRM cannot double-fire. */
	let buying = $state(false);
	let mainEl: HTMLElement | undefined = $state();
	/** The entry that opened a panel, so closing it can return focus. */
	let triggerId = $state<string | null>(null);
	let triggerEl: HTMLElement | null = null;
	/** The shelf row or hero the trigger sat in, to find it again after a remount. */
	let triggerRowId: string | null = null;
	let triggerHero = false;
	/** True while the search overlay sits over the screen. */
	let searchOpen = $state(false);

	/** The frozen storefront base: the display body with the saved decoration. */
	const storefront = storefrontBase(storeAvatar.loadout);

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

	const heroEntries = $derived(buildHeroEntries(catalogue, visible, visibleRuleItems, HERO_COUNT));
	const homeRows = $derived(
		buildHomeRows({
			catalogue,
			visible,
			visibleRules: visibleRuleItems,
			popularOrder,
			nowMs,
			perRow: ROW_LIMIT
		})
	);
	/** A type has a tile only while it has something to show. */
	const shopTypes = $derived(listedShopTypes(visible, visibleRuleItems.length));

	const feed = $derived(storeShopSpace.feed);
	/** True while a type tile or a See all grid sits over the current feed. */
	const drilledIn = $derived(typeFeed !== null || themeRowId !== null);
	const showHome = $derived(feed === "home" && !drilledIn);

	const emptyLabel = $derived(shopItemText("shop_empty_slot", "Nothing here yet.", locale));
	const noResultsLabel = $derived(shopItemText("shop_no_results", "No items match.", locale));

	function rowTitle(title: ShelfRowTitle): string {
		return title.kind === "message" ? shopItemText(title.key, title.fallback, locale) : title.text;
	}

	/** What the search may find: the listed items, then the listed rule sets. */
	const searchableEntries = $derived<SearchEntry[]>([
		...visible.map((item): SearchEntry => ({ kind: "item", item })),
		...visibleRuleItems.map((item): SearchEntry => ({ kind: "rule", item }))
	]);

	/** The open themed row with every item, not only the shelf's first few. */
	const themeRow = $derived.by(() => {
		if (themeRowId === null) return null;
		const rows = buildHomeRows({
			catalogue,
			visible,
			visibleRules: visibleRuleItems,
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

	function matchesRarity(value: Rarity): boolean {
		return rarity === "all" || value === rarity;
	}

	/** Paid palettes for sale or owned, lowest rarity first. */
	const paletteCards = $derived(
		catalogue.palettes
			.filter((palette) => palette.starter !== true)
			.filter((palette) => palettePrice(palette) !== null || isPaletteOwned(palette, owned))
			.sort((a, b) => compareRarity(paletteRarity(a), paletteRarity(b)))
	);

	/** The Home Palettes row: shown only while one palette is left to buy. */
	const homePalettes = $derived(
		paletteCards.some((palette) => isPaletteBuyable(palette, owned))
			? paletteCards.slice(0, ROW_LIMIT)
			: []
	);

	/** Palettes are character colours, so they shelf after the Avatar items. */
	const paletteShelf = $derived(typeFeed === "avatar" ? paletteCards : []);

	/** The grid's shop entries after the rarity and name filters; type grids sort. */
	const filteredSource = $derived.by((): ShopEntry[] => {
		const matching = gridSource.filter(
			(item) => matchesRarity(item.rarity) && matchesQuery(itemName(item), query)
		);
		const keepsViewOrder = typeFeed === null || (sort === "popular" && popularOrder.length === 0);
		if (keepsViewOrder) return matching;
		const entries = matching.map((item): SearchEntry =>
			isRuleSetItem(item) ? { kind: "rule", item } : { kind: "item", item }
		);
		return searchEntries(entries, {
			query: "",
			type: "all",
			sort,
			popularOrder,
			nowMs,
			nameOf: (entry) => itemName(entry.item)
		}).map((entry) => entry.item);
	});

	/** The grid's cards: filtered entries, then the palette shelf in its own order. */
	const gridEntries = $derived<GridEntry[]>([
		...filteredSource,
		...paletteShelf.filter(
			(palette) =>
				matchesRarity(paletteRarity(palette)) && matchesQuery(paletteName(palette), query)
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
		itemView = null;
		confirming = null;
		paletteView = null;
		confirmingPalette = null;
		typeFeed = null;
		themeRowId = null;
		rarity = "all";
		query = "";
		sort = "popular";
		storeShopSpace.feed = next;
	}

	/** A drill-in unmounts Home, so focus moves to the new grid's title. */
	async function focusGridTitle(): Promise<void> {
		await tick();
		mainEl?.querySelector<HTMLElement>(".feed-title")?.focus();
	}

	/**
	 * Back closes an open purchase modal first, then the palette view or the
	 * item view, then a type or themed grid shows Home; from a feed it leaves
	 * the Shop.
	 */
	function goBack(): void {
		if (confirming) {
			closeConfirm();
			return;
		}
		if (confirmingPalette) {
			closePaletteConfirm();
			return;
		}
		if (paletteView) {
			void closePaletteView();
			return;
		}
		if (itemView) {
			void closeItemView();
			return;
		}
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
		homeFocusTarget()?.focus();
	}

	function homeFocusTarget(): HTMLElement | undefined {
		return (
			mainEl?.querySelector<HTMLElement>('[data-row-id] [data-item-id][tabindex="0"]') ??
			mainEl?.querySelector<HTMLElement>(".type-tile") ??
			undefined
		);
	}

	function openType(type: ShopType): void {
		themeRowId = null;
		typeFeed = type;
		void focusGridTitle();
	}

	function openRow(row: HomeRowSpec): void {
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
		triggerRowId = triggerEl?.closest<HTMLElement>("[data-row-id]")?.dataset.rowId ?? null;
		triggerHero = triggerEl?.closest("[data-hero-id]") != null;
	}

	/** The control for the trigger after the feed remounted: same row or hero. */
	function findTrigger(id: string | null): HTMLElement | undefined {
		if (id === null || !mainEl) return undefined;
		if (triggerHero) {
			const heroes = [...mainEl.querySelectorAll<HTMLElement>("[data-hero-id]")];
			return (
				heroes.find((hero) => hero.dataset.heroId === id)?.querySelector("button") ?? undefined
			);
		}
		const rows = [...mainEl.querySelectorAll<HTMLElement>("[data-row-id]")];
		const scope = rows.find((shelf) => shelf.dataset.rowId === triggerRowId) ?? mainEl;
		const cards = [...scope.querySelectorAll<HTMLElement>("[data-item-id]")];
		return cards.find((entry) => entry.dataset.itemId === id);
	}

	async function returnFocus(): Promise<void> {
		const id = triggerId;
		// INFO: let the panel unmount before moving focus back to the shelf.
		await tick();
		if (triggerEl?.isConnected) {
			triggerEl.focus();
			return;
		}
		// INFO: a buy can drop the trigger's row (the last palette for sale
		// empties the Home Palettes row), so focus falls back to the feed.
		const target =
			findTrigger(id) ?? mainEl?.querySelector<HTMLElement>(".feed-title") ?? homeFocusTarget();
		target?.focus();
	}

	/** Shows the entry in the item view in place of the feed. */
	function openItemView(entry: ShopEntry): void {
		rememberTrigger(entry.id);
		paletteView = null;
		confirmingPalette = null;
		confirming = null;
		buyError = null;
		buying = false;
		listScroll = resetScrollers();
		itemView = entry;
	}

	async function closeItemView(): Promise<void> {
		itemView = null;
		closeConfirm();
		await returnFocus();
		restoreScrollers(listScroll);
		listScroll = [];
	}

	/**
	 * Scrolls every scrolled ancestor of the feed to the top, so the item view
	 * opens at its stage whichever pane scrolls (shell or shop screen), and
	 * returns their offsets so closing can put the list back.
	 */
	function resetScrollers(): ScrollMark[] {
		const marks: ScrollMark[] = [];
		for (let element = mainEl?.parentElement; element; element = element.parentElement) {
			if (element.scrollTop <= 0) continue;
			marks.push({ element, top: element.scrollTop });
			element.scrollTop = 0;
		}
		return marks;
	}

	function restoreScrollers(marks: ScrollMark[]): void {
		for (const { element, top } of marks) {
			if (element.isConnected) element.scrollTop = top;
		}
	}

	/** The item view's Buy (or Use): the purchase modal opens over it. */
	function openConfirm(): void {
		buyError = null;
		buying = false;
		confirming = itemView;
	}

	function closeConfirm(): void {
		confirming = null;
		buyError = null;
		buying = false;
	}

	/** Shows the palette in the palette view in place of the feed. */
	function openPaletteView(palette: Palette): void {
		rememberTrigger(palette.id);
		itemView = null;
		confirming = null;
		confirmingPalette = null;
		buyError = null;
		buying = false;
		listScroll = resetScrollers();
		paletteView = palette;
	}

	async function closePaletteView(): Promise<void> {
		paletteView = null;
		closePaletteConfirm();
		await returnFocus();
		restoreScrollers(listScroll);
		listScroll = [];
	}

	/** The palette view's Buy: the purchase modal opens over it. */
	function openPaletteConfirm(): void {
		buyError = null;
		buying = false;
		confirmingPalette = paletteView;
	}

	function closePaletteConfirm(): void {
		confirmingPalette = null;
		buyError = null;
		buying = false;
	}

	function openSearch(): void {
		searchOpen = true;
	}

	function closeSearch(): void {
		searchOpen = false;
	}

	/**
	 * Opens the rule set over the Rules grid, so Back lands on that grid and
	 * focus returns to the rule set's card there, not to the unmounted opener.
	 */
	function openRuleSetInGrid(item: RuleSetItem): void {
		selectFeed("home");
		typeFeed = "rules";
		openItemView(item);
		triggerEl = null;
		triggerRowId = null;
		triggerHero = false;
	}

	/** A picked result closes the search and opens its item view. */
	function openSearchResult(entry: SearchEntry): void {
		closeSearch();
		if (entry.kind === "rule") openRuleSetInGrid(entry.item);
		else openItemView(entry.item);
	}

	/** A hero item opens over Home; a rule-set hero opens over the Rules grid. */
	function openHero(entry: HeroEntry): void {
		if (entry.kind === "rule") openRuleSetInGrid(entry.item);
		else openItemView(entry.item);
	}

	/** The hero art bakes the storefront avatar already wearing the item. */
	function heroLoadout(item: CatalogueItem): Loadout {
		return itemPreviewLoadout(item, storefront, owned.has(item.id));
	}

	/** After a buy the action turns to Owned, so focus moves to the view's name. */
	async function focusViewName(): Promise<void> {
		await tick();
		if (document.activeElement && document.activeElement !== document.body) return;
		mainEl
			?.querySelector<HTMLElement>(":is(.item-view, .palette-view) .view-name")
			?.focus({ preventScroll: true });
	}

	/** CONFIRM: buy the confirmed entry and close on success, else keep the reason. */
	async function confirmPurchase(shownPrice: number): Promise<void> {
		const item = confirming;
		if (!item || buying) return;

		buying = true;
		const result = await storeShop.buy(item.id, shownPrice);
		buying = false;

		if (result.ok) {
			balance = result.balance;
			// INFO: a fresh Set, so the cards' OWNED ribbons re-render.
			owned = new Set(storeShop.owned);
			closeConfirm();
			await focusViewName();
		} else {
			buyError = result.reason;
			if (result.reason === "price_changed") changedPrice = result.price;
		}
	}

	/** CONFIRM on a palette: buy it and close on success, else keep the reason. */
	async function confirmPalettePurchase(shownPrice: number): Promise<void> {
		const palette = confirmingPalette;
		if (!palette || buying) return;

		buying = true;
		const result = await storeShop.buy(palette.id, shownPrice);
		buying = false;

		if (result.ok) {
			balance = result.balance;
			owned = new Set(storeShop.owned);
			closePaletteConfirm();
			await focusViewName();
		} else {
			buyError = result.reason;
			if (result.reason === "price_changed") changedPrice = result.price;
		}
	}

	function registerFromShop(): void {
		closeConfirm();
		closePaletteConfirm();
		storeNavigation.gotoAuth("register");
	}

	/** The wishlist control on a card or the item view; the store updates optimistically. */
	function toggleWishlist(item: ShopEntry): void {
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
			items: shopNavItems(locale, { getBlanks: !guest }),
			// INFO: a getter, so picking a feed restyles the nav without
			// re-registering the whole context.
			get activeId() {
				return drilledIn || itemView !== null || paletteView !== null ? null : storeShopSpace.feed;
			},
			onSelect: (id) => {
				if (id === GET_BLANKS_NAV_ID) void storeBlanks.openSheet();
				else selectFeed(id as ShopFeed);
			},
			onBack: goBack,
			search: {
				label: shopItemText("nav_ctx_search", "Search", locale),
				onOpen: openSearch
			}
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
		onselect={() => openItemView(item)}
		ontoggle={() => toggleWishlist(item)}
	/>
{/snippet}

{#snippet homeCard(item: CatalogueItem, tabbable: boolean)}
	{@render marketCard(item, tabbable, true)}
{/snippet}

{#snippet paletteCard(palette: Palette, tabbable: boolean)}
	<PaletteCard
		{palette}
		{owned}
		viewer={storefront}
		selected={tabbable}
		onselect={() => openPaletteView(palette)}
	/>
{/snippet}

{#snippet searchCard(entry: SearchEntry, tabbable: boolean)}
	{#if entry.kind === "rule"}
		<RuleSetCard
			item={entry.item}
			owned={owned.has(entry.item.id)}
			selected={tabbable}
			onselect={() => openSearchResult(entry)}
		/>
	{:else}
		<MarketplaceCard
			item={entry.item}
			owned={owned.has(entry.item.id)}
			selected={tabbable}
			loadout={storefront}
			{nowMs}
			showTypePlate={true}
			wishlisted={storeShop.wishlist.has(entry.item.id)}
			wishlistCount={storeShop.wishlistCount(entry.item.id)}
			showWishlist={!guest}
			onselect={() => openSearchResult(entry)}
			ontoggle={() => toggleWishlist(entry.item)}
		/>
	{/if}
{/snippet}

{#snippet gridCard(entry: GridEntry, tabbable: boolean)}
	{#if isPalette(entry)}
		{@render paletteCard(entry, tabbable)}
	{:else if isRuleSetItem(entry)}
		<RuleSetCard
			item={entry}
			owned={owned.has(entry.id)}
			selected={tabbable}
			onselect={() => openItemView(entry)}
		/>
	{:else}
		{@render marketCard(entry, tabbable, typeFeed === null)}
	{/if}
{/snippet}

<div class="shop-screen" style:background-color={HOME_BACKGROUND_BASE_CSS}>
	<ShopBackdrop dim={0.15} />

	<main
		class="shop-main"
		bind:this={mainEl}
		data-shop-view={itemView ? "item" : paletteView ? "palette" : showHome ? "home" : "grid"}
	>
		{#if paletteView}
			<PaletteView
				palette={paletteView}
				{owned}
				viewer={storefront}
				onbuy={openPaletteConfirm}
				onclose={closePaletteView}
			/>
		{:else if itemView}
			<ItemView
				item={itemView}
				owned={owned.has(itemView.id)}
				viewer={storefront}
				wishlisted={storeShop.wishlist.has(itemView.id)}
				wishlistCount={storeShop.wishlistCount(itemView.id)}
				showWishlist={!guest && !isRuleSetItem(itemView)}
				{nowMs}
				onbuy={openConfirm}
				ontoggle={() => itemView && toggleWishlist(itemView)}
				onclose={closeItemView}
			/>
		{:else if showHome}
			<ShopHome
				rows={homeRows}
				{heroEntries}
				types={shopTypes}
				loadout={heroLoadout}
				{owned}
				cardFor={homeCard}
				palettes={homePalettes}
				paletteCardFor={paletteCard}
				onhero={openHero}
				onruleset={openRuleSetInGrid}
				ontype={openType}
				onseeall={openRow}
				onpalettes={() => openType("avatar")}
			/>
		{:else}
			<ShopFilters bind:rarity bind:query bind:sort showSort={typeFeed !== null} />
			<FeedGrid title={gridTitle} items={gridEntries} card={gridCard} empty={gridEmptyLabel} />
		{/if}
	</main>

	{#if confirming}
		<PurchaseModal
			item={confirming}
			owned={owned.has(confirming.id)}
			{balance}
			{guest}
			loadout={storefront}
			pending={buying}
			onconfirm={confirmPurchase}
			oncancel={closeConfirm}
			onregister={registerFromShop}
			error={buyError}
			{priceOverride}
		/>
	{/if}

	{#if confirmingPalette}
		<PurchaseModal
			item={confirmingPalette}
			owned={isPaletteOwned(confirmingPalette, owned)}
			{balance}
			{guest}
			loadout={storefront}
			pending={buying}
			onconfirm={confirmPalettePurchase}
			oncancel={closePaletteConfirm}
			onregister={registerFromShop}
			error={buyError}
			{priceOverride}
		/>
	{/if}

	{#if searchOpen}
		<ShopSearchOverlay
			entries={searchableEntries}
			types={shopTypes}
			{popularOrder}
			{nowMs}
			{locale}
			cardFor={searchCard}
			onclose={closeSearch}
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

	.shop-main {
		position: relative;
		z-index: 1;
		display: flex;
		flex: 1;
		flex-direction: column;
		gap: 1rem;
		min-width: 0;
		min-height: 0;
	}

	/* INFO: a preview expanded to the viewport must clear the shell top bar.
	   The pane is its own stacking context, so the overlay's z-index cannot
	   reach past it from inside. */
	.shop-screen:has(:global(.is-fullscreen)) .shop-main {
		z-index: 300;
	}
</style>
