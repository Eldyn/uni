<!-- My Collection: one view per collection section, picked in the contextual
     nav. Avatar is the wardrobe; cards, board, background and rules list their
     items with an action bar for the picked one, and each table slot's
     Default tile clears that slot back to the standard look; palettes lists the paid
     palettes; the other sections are coming soon. A picked card, board or
     background item also shows in a game preview at the top of the action
     bar; a wide table puts that bar in a column right of the items.
     The nav's Back first closes an open purchase modal, then leaves an open
     avatar slot, then the screen. -->
<script lang="ts">
	import { serverNow } from "$lib/content/serverClock";
	import { onMount, untrack } from "svelte";
	import BlankIcon from "$components/common/BlankIcon.svelte";
	import AvatarSection from "$components/collection/AvatarSection.svelte";
	import PaletteSection from "$components/collection/PaletteSection.svelte";
	import TypeSection from "$components/collection/TypeSection.svelte";
	import { itemLabelKey, shopItemText } from "$components/shop/ItemCard.svelte";
	import CardSkinGallery from "$components/shop/CardSkinGallery.svelte";
	import LazyGamePreviewStage from "$components/shop/LazyGamePreviewStage.svelte";
	import PurchaseModal from "$components/shop/PurchaseModal.svelte";
	import ShopBackdrop from "$components/shop/ShopBackdrop.svelte";
	import { activeSale, getCatalogue } from "$lib/avatar/catalogue";
	import { cosmeticArtUrl } from "$lib/avatar/cosmeticArt";
	import { defaultLoadout } from "$lib/avatar/defaultLoadout";
	import { isPaletteOwned } from "$lib/avatar/palettes";
	import { storefrontBase } from "$lib/avatar/previewLoadout";
	import { isCosmeticSlot } from "$lib/avatar/types";
	import type {
		AvatarSlot,
		CatalogueItem,
		CosmeticSlot,
		ItemAsset,
		Palette
	} from "$lib/avatar/types";
	import type { TableLook } from "$lib/cosmetics/cosmeticView.svelte";
	import { isLockedSecret } from "$lib/collection/collectionRows";
	import { defaultArtUrl, defaultEntryId } from "$lib/collection/defaultEntries";
	import { HOME_BACKGROUND_BASE_CSS } from "$lib/shaders/homePalette";
	import { collectionNavItems } from "$lib/shop/navItems";
	import { DEFAULT_CARD_FACE_ASSET } from "$lib/shop/skinGallery";
	import { rarityLabelColour, rarityLabelKey } from "$lib/shop/rarity";
	import { readableModId, type RuleSetItem } from "$lib/shop/rules";
	import type { BuyFailure } from "$lib/shop/shopBackend";
	import { storeAuth } from "$stores/auth.svelte";
	import { storeAvatar } from "$stores/avatar.svelte";
	import { storeCosmetics } from "$stores/cosmetics.svelte";
	import { storeI18n } from "$stores/i18n.svelte";
	import { storeNavContext } from "$stores/navContext.svelte";
	import { storeNavigation } from "$stores/navigation.svelte";
	import { storeShop } from "$stores/shop.svelte";
	import { storeShopSpace, type CollectionSection } from "$stores/shopSpace.svelte";

	type TableSection = "cards" | "board" | "background" | "rules";
	type ShopEntry = CatalogueItem | RuleSetItem | Palette;

	const TABLE_SECTIONS = new Set<CollectionSection>(["cards", "board", "background", "rules"]);

	const catalogue = getCatalogue();
	const nowMs = serverNow();
	const locale = $derived(storeI18n.locale);
	const guest = $derived(storeAuth.isGuest);
	const section = $derived(storeShopSpace.section);

	/** The last wardrobe request this screen has applied. */
	let seenWardrobeRequest = storeNavigation.wardrobeRequest;
	let activeSlot = $state<AvatarSlot | null>(storeNavigation.consumeWardrobeSlot());
	let selectedItem = $state<CatalogueItem | null>(null);
	let selectedRuleSet = $state<RuleSetItem | null>(null);
	/** The slot whose Default tile is picked. */
	let selectedDefault = $state<CosmeticSlot | null>(null);
	let selectedPaletteId = $state<string | null>(null);
	let equipFailed = $state(false);
	let avatarSection = $state<ReturnType<typeof AvatarSection> | undefined>();

	let confirming = $state<ShopEntry | null>(null);
	let buying = $state(false);
	let buyError = $state<BuyFailure | null>(null);
	let changedPrice = $state(0);
	const priceOverride = $derived(buyError === "price_changed" ? changedPrice : null);

	/** Bumped after a fetch or a purchase, so the owned list is read again. */
	let ownedVersion = $state(0);
	const ownedIds = $derived.by(() => {
		void ownedVersion;
		const ids = new Set<string>(storeShop.owned);
		for (const item of catalogue.items) if (item.starter === true) ids.add(item.id);
		return ids;
	});
	const balance = $derived.by(() => {
		void ownedVersion;
		return storeShop.balance;
	});

	const viewer = $derived(storeAvatar.loadout ?? defaultLoadout());
	const equippedIds = $derived(
		new Set(
			Object.values(storeCosmetics.slots).filter((id): id is string => typeof id === "string")
		)
	);
	const emptySlots = $derived(
		new Set(
			(Object.keys(storeCosmetics.slots) as CosmeticSlot[]).filter(
				(slot) => storeCosmetics.slots[slot] === null
			)
		)
	);

	const comingSoonText = $derived(shopItemText("collection_coming_soon", "Coming soon", locale));
	const equipLabel = $derived(shopItemText("collection_equip", "Equip", locale));
	const equippedLabel = $derived(shopItemText("collection_equipped", "Equipped", locale));
	const buyLabel = $derived(shopItemText("collection_buy", "Buy", locale));
	const currencyName = $derived(shopItemText("shop_currency_name", "Blank", locale));
	const registerPrompt = $derived(
		shopItemText("wardrobe_register_to_customise", "Register to customise", locale)
	);
	const registerLabel = $derived(shopItemText("shop_register", "Register", locale));
	const equipFailedText = $derived(
		shopItemText("collection_equip_failed_table", "Could not equip this item.", locale)
	);
	const defaultName = $derived(shopItemText("collection_default", "Default", locale));
	const defaultHint = $derived(
		shopItemText("collection_default_hint", "The standard look, with no item.", locale)
	);

	// INFO: an openWardrobe while the screen is open lands here; each request
	// opens its slot, or the slot list, even when the slot is the same.
	$effect(() => {
		const request = storeNavigation.wardrobeRequest;
		if (request === seenWardrobeRequest) return;
		seenWardrobeRequest = request;
		untrack(() => {
			closeConfirm();
			clearSelection();
			activeSlot = storeNavigation.consumeWardrobeSlot();
		});
	});

	function clearSelection(): void {
		selectedItem = null;
		selectedRuleSet = null;
		selectedDefault = null;
		selectedPaletteId = null;
		equipFailed = false;
	}

	function selectSection(id: CollectionSection): void {
		if (storeShopSpace.section === "avatar" && id !== "avatar") {
			if (avatarSection && !avatarSection.requestLeave(() => applySection(id))) return;
		}
		applySection(id);
	}

	function applySection(id: CollectionSection): void {
		storeShopSpace.section = id;
		activeSlot = null;
		closeConfirm();
		clearSelection();
	}

	function goBack(): void {
		if (confirming) {
			closeConfirm();
			return;
		}
		if (storeShopSpace.section === "avatar" && avatarSection?.back()) return;
		if (storeShopSpace.section === "avatar" && activeSlot !== null) {
			activeSlot = null;
			return;
		}
		storeNavigation.back();
	}

	$effect(() => {
		storeShopSpace.remember("collection");
		storeNavContext.current = {
			items: collectionNavItems(locale),
			// INFO: a getter, so picking a section restyles the nav without
			// re-registering the whole context.
			get activeId() {
				return storeShopSpace.section;
			},
			onSelect: (id) => selectSection(id as CollectionSection),
			onBack: goBack
		};
		return () => (storeNavContext.current = undefined);
	});

	function selectTile(item: CatalogueItem): void {
		selectedItem = item;
		selectedRuleSet = null;
		selectedDefault = null;
		equipFailed = false;
	}

	function selectRuleSet(item: RuleSetItem): void {
		selectedRuleSet = item;
		selectedItem = null;
		selectedDefault = null;
		equipFailed = false;
	}

	function selectDefault(slot: CosmeticSlot): void {
		selectedDefault = slot;
		selectedItem = null;
		selectedRuleSet = null;
		equipFailed = false;
	}

	function itemName(item: CatalogueItem): string {
		return isLockedSecret(item, ownedIds)
			? shopItemText("collection_secret_name", "???", locale)
			: shopItemText(itemLabelKey(item.id), item.name, locale);
	}

	function isRuleSetOwned(item: RuleSetItem): boolean {
		return ownedIds.has(item.id) || item.starter;
	}

	function modName(id: string): string {
		return shopItemText(`rule_label_${id}`, readableModId(id), locale);
	}

	type ActionMode = "equip" | "equipped" | "buy" | "register" | "none";

	const actionMode = $derived.by((): ActionMode => {
		if (selectedDefault !== null) {
			if (guest) return "register";
			return storeCosmetics.slots[selectedDefault] === null ? "equipped" : "equip";
		}
		const item = selectedItem;
		if (item === null || isLockedSecret(item, ownedIds)) return "none";
		if (!ownedIds.has(item.id)) return "buy";
		if (!isCosmeticSlot(item.slot)) return "none";
		if (guest) return "register";
		return storeCosmetics.slots[item.slot as CosmeticSlot] === item.id ? "equipped" : "equip";
	});
	/** The picked table item the game preview shows; a locked secret stays hidden. */
	const previewItem = $derived.by((): CatalogueItem | null => {
		const item = selectedItem;
		if (item === null || !isCosmeticSlot(item.slot) || isLockedSecret(item, ownedIds)) return null;
		return item;
	});
	const previewing = $derived(previewItem !== null || selectedDefault !== null);
	const previewOverride = $derived.by((): Partial<TableLook> => {
		if (selectedDefault !== null) return { [selectedDefault]: null };
		return previewItem ? { [previewItem.slot]: previewItem.id } : {};
	});
	const previewPoster = $derived.by((): string | null => {
		if (selectedDefault !== null) return defaultArtUrl(selectedDefault);
		return previewItem ? cosmeticArtUrl(previewItem) : null;
	});
	/** The picked card face (a skin or the Default deck), shown by the Art view. */
	const previewSkinAsset = $derived.by((): ItemAsset | null => {
		if (selectedDefault === "card_face") return DEFAULT_CARD_FACE_ASSET;
		return previewItem?.slot === "card_face" ? previewItem.asset : null;
	});
	const previewSkinName = $derived(
		selectedDefault !== null ? defaultName : previewItem ? itemName(previewItem) : ""
	);
	let skinArtChosen = $state(false);
	const showSkinArt = $derived(skinArtChosen && previewSkinAsset !== null);
	const previewModesLabel = $derived(shopItemText("shop_view_modes", "Preview mode", locale));
	const gameModeLabel = $derived(shopItemText("shop_view_game", "Game", locale));
	const artModeLabel = $derived(shopItemText("shop_view_art", "Art", locale));

	const previewLabel = $derived.by(() => {
		const name = selectedDefault !== null ? defaultName : previewItem ? itemName(previewItem) : "";
		if (name === "") return "";
		return shopItemText("shop_preview_game_label", `${name}, in game`, locale, { name });
	});

	const selectedPrice = $derived(
		selectedItem ? (activeSale(selectedItem, nowMs)?.price ?? selectedItem.price) : 0
	);

	const PREVIEW_MODE_KEYS = ["ArrowLeft", "ArrowRight", "ArrowUp", "ArrowDown", "Home", "End"];

	/** Arrow keys move the pick between Game and Art, as in a radio group. */
	function togglePreviewMode(event: KeyboardEvent): void {
		if (!PREVIEW_MODE_KEYS.includes(event.key)) return;
		event.preventDefault();
		skinArtChosen = event.key === "Home" ? false : event.key === "End" ? true : !skinArtChosen;
		const group = (event.currentTarget as HTMLElement).parentElement;
		group?.querySelector<HTMLElement>('[aria-checked="true"]')?.focus();
	}

	async function equipSelected(): Promise<void> {
		if (actionMode !== "equip") return;
		const slot = selectedDefault;
		if (slot !== null) {
			equipFailed = false;
			const result = await storeCosmetics.unequip(slot);
			if (!result.ok && selectedDefault === slot) equipFailed = true;
			return;
		}
		const item = selectedItem;
		if (item === null) return;
		equipFailed = false;
		const result = await storeCosmetics.equip(item.slot as CosmeticSlot, item.id);
		if (!result.ok && selectedItem?.id === item.id) equipFailed = true;
	}

	function isEntryOwned(entry: ShopEntry): boolean {
		return "swatches" in entry ? isPaletteOwned(entry, ownedIds) : ownedIds.has(entry.id);
	}

	function buyPalette(palette: Palette): void {
		buyError = null;
		confirming = palette;
	}

	function openPurchase(): void {
		const entry = selectedItem ?? selectedRuleSet;
		if (entry === null) return;
		buyError = null;
		confirming = entry;
	}

	/** CONFIRM: buy the item and close on success, else keep the reason. */
	async function confirmPurchase(shownPrice: number): Promise<void> {
		const item = confirming;
		if (!item || buying) return;

		buying = true;
		const result = await storeShop.buy(item.id, shownPrice);
		buying = false;

		if (!result.ok) {
			buyError = result.reason;
			if (result.reason === "price_changed") changedPrice = result.price;
			return;
		}
		ownedVersion++;
		closeConfirm();
	}

	function closeConfirm(): void {
		confirming = null;
		buyError = null;
	}

	function registerFromCollection(): void {
		closeConfirm();
		storeNavigation.gotoAuth("register");
	}

	onMount(() => {
		if (storeAuth.isLoggedIn && storeShop.status === "idle") {
			void storeShop.fetchMine()?.then(() => ownedVersion++);
		}
	});
</script>

{#snippet itemAction(item: CatalogueItem)}
	<div class="action-info">
		<p class="action-name">{itemName(item)}</p>
		{#if isLockedSecret(item, ownedIds)}
			{#if item.secret}
				<p class="action-hint">{item.secret.hint}</p>
			{/if}
		{:else}
			<span
				class="action-rarity pixel-bordered"
				style="--pc-fill: {rarityLabelColour(item.rarity)}"
			>
				{shopItemText(rarityLabelKey(item.rarity), item.rarity, locale)}
			</span>
		{/if}
		{#if actionMode === "register"}
			<p class="action-hint">{registerPrompt}</p>
		{/if}
		{#if equipFailed}
			<p class="action-error" role="alert">{equipFailedText}</p>
		{/if}
	</div>
	{#if actionMode === "buy"}
		<button
			type="button"
			class="btn action-primary"
			aria-label="{buyLabel}, {selectedPrice} {currencyName}"
			onclick={openPurchase}
		>
			<span>{buyLabel}</span>
			<BlankIcon />
			<span>{selectedPrice}</span>
		</button>
	{:else if actionMode === "equip"}
		<button type="button" class="btn action-primary" onclick={equipSelected}>
			{equipLabel}
		</button>
	{:else if actionMode === "equipped"}
		<button type="button" class="btn-secondary action-primary" disabled>
			{equippedLabel}
		</button>
	{:else if actionMode === "register"}
		<button type="button" class="btn action-primary" onclick={registerFromCollection}>
			{registerLabel}
		</button>
	{/if}
{/snippet}

{#snippet defaultAction()}
	<div class="action-info">
		<p class="action-name">{defaultName}</p>
		<p class="action-hint">{defaultHint}</p>
		{#if actionMode === "register"}
			<p class="action-hint">{registerPrompt}</p>
		{/if}
		{#if equipFailed}
			<p class="action-error" role="alert">{equipFailedText}</p>
		{/if}
	</div>
	{#if actionMode === "equip"}
		<button type="button" class="btn action-primary" onclick={equipSelected}>
			{equipLabel}
		</button>
	{:else if actionMode === "equipped"}
		<button type="button" class="btn-secondary action-primary" disabled>
			{equippedLabel}
		</button>
	{:else if actionMode === "register"}
		<button type="button" class="btn action-primary" onclick={registerFromCollection}>
			{registerLabel}
		</button>
	{/if}
{/snippet}

{#snippet ruleSetInfo(item: RuleSetItem)}
	<div class="action-info">
		<p class="action-name">{shopItemText(itemLabelKey(item.id), item.name, locale)}</p>
		<span class="action-rarity pixel-bordered" style="--pc-fill: {rarityLabelColour(item.rarity)}">
			{shopItemText(rarityLabelKey(item.rarity), item.rarity, locale)}
		</span>
		<ul class="action-mods">
			{#each item.mods as mod (mod)}
				<li>{modName(mod)}</li>
			{/each}
		</ul>
	</div>
	{#if !isRuleSetOwned(item)}
		<button
			type="button"
			class="btn action-primary"
			aria-label="{buyLabel}, {item.price} {currencyName}"
			onclick={openPurchase}
		>
			<span>{buyLabel}</span>
			<BlankIcon />
			<span>{item.price}</span>
		</button>
	{/if}
{/snippet}

<div class="customisation-screen" style:background-color={HOME_BACKGROUND_BASE_CSS}>
	<ShopBackdrop dim={0.45} />

	<div class="collection-body" data-section={section}>
		{#if section === "avatar"}
			<AvatarSection
				bind:this={avatarSection}
				{activeSlot}
				onslotchange={(slot) => (activeSlot = slot)}
			/>
		{:else if TABLE_SECTIONS.has(section)}
			<div class="collection-table" data-previewing={previewing ? "true" : undefined}>
				<TypeSection
					section={section as TableSection}
					{viewer}
					owned={ownedIds}
					{equippedIds}
					{emptySlots}
					{nowMs}
					selectedId={selectedItem?.id ??
						(selectedDefault !== null ? defaultEntryId(selectedDefault) : null)}
					ontile={selectTile}
					ondefault={selectDefault}
					onruleset={selectRuleSet}
				/>

				{#if selectedItem || selectedRuleSet || selectedDefault}
					<div class="collection-action">
						{#if previewing}
							<div class="collection-preview">
								{#if showSkinArt && previewSkinAsset}
									<div class="collection-skin-art">
										<CardSkinGallery asset={previewSkinAsset} itemName={previewSkinName} />
									</div>
								{:else}
									<LazyGamePreviewStage
										override={previewOverride}
										posterUrl={previewPoster}
										label={previewLabel}
									/>
								{/if}
							</div>
							{#if previewSkinAsset}
								<div
									class="preview-modes pixel-bordered"
									role="radiogroup"
									aria-label={previewModesLabel}
								>
									<button
										type="button"
										class="preview-mode"
										role="radio"
										aria-checked={!skinArtChosen}
										tabindex={skinArtChosen ? -1 : 0}
										onclick={() => (skinArtChosen = false)}
										onkeydown={togglePreviewMode}
									>
										{gameModeLabel}
									</button>
									<button
										type="button"
										class="preview-mode"
										role="radio"
										aria-checked={skinArtChosen}
										tabindex={skinArtChosen ? 0 : -1}
										onclick={() => (skinArtChosen = true)}
										onkeydown={togglePreviewMode}
									>
										{artModeLabel}
									</button>
								</div>
							{/if}
						{/if}
						<div class="action-row">
							{#if selectedDefault}
								{@render defaultAction()}
							{:else if selectedItem}
								{@render itemAction(selectedItem)}
							{:else if selectedRuleSet}
								{@render ruleSetInfo(selectedRuleSet)}
							{/if}
						</div>
					</div>
				{/if}
			</div>
		{:else if section === "palettes"}
			<PaletteSection
				{viewer}
				owned={ownedIds}
				selectedId={selectedPaletteId}
				onselect={(palette) => (selectedPaletteId = palette.id)}
				onbuy={buyPalette}
			/>
		{:else}
			<p class="collection-coming-soon">{comingSoonText}</p>
		{/if}
	</div>
</div>

{#if confirming}
	<PurchaseModal
		item={confirming}
		owned={isEntryOwned(confirming)}
		{balance}
		{guest}
		loadout={storefrontBase(storeAvatar.loadout)}
		pending={buying}
		error={buyError}
		{priceOverride}
		onconfirm={confirmPurchase}
		oncancel={closeConfirm}
		onregister={registerFromCollection}
	/>
{/if}

<style>
	.customisation-screen {
		position: relative;
		display: flex;
		flex-direction: column;
		/* Fill the shell's main pane and scroll inside it, so the shader
		   backdrop never spills past the TopBar/NavBar chrome. */
		height: 100%;
		min-height: 0;
		overflow-x: hidden;
		overflow-y: auto;
		padding: 1rem;
	}

	/* INFO: the body is the size container of the table layout below; a
	   container query never styles the container itself, so it cannot sit
	   on the table. */
	.collection-body {
		container-type: inline-size;
		container-name: collection-body;
		position: relative;
		z-index: 1;
		display: flex;
		flex-direction: column;
		flex: 1 0 auto;
		min-width: 0;
	}

	.collection-table {
		display: flex;
		flex-direction: column;
		gap: 1rem;
		min-width: 0;
	}

	.collection-action {
		position: sticky;
		bottom: 0;
		z-index: 2;
		display: flex;
		flex-direction: column;
		align-items: stretch;
		gap: 0.75rem;
		padding: 0.75rem;
		border: 2px solid var(--border);
		/* INFO: not fully opaque on purpose: Chrome culls the backdrop canvas
		   under an opaque layer at a wrong offset and leaves a flat hole. */
		background: color-mix(in srgb, var(--surface) 97%, transparent);
	}

	/* INFO: on a narrow table the preview panel is too tall to float over
	   the tiles, so it follows them in the flow instead of sticking. */
	.collection-table[data-previewing="true"] .collection-action {
		position: static;
	}

	.collection-preview {
		align-self: center;
		width: min(100%, calc(60vh * 4 / 3));
	}

	/* INFO: the Art view keeps the 4:3 frame of the game preview, so the
	   Game/Art toggle never moves the action row. */
	.collection-skin-art {
		position: relative;
		width: 100%;
		aspect-ratio: 4 / 3;
		overflow: hidden;
		border: 2px solid var(--border);
		background-color: var(--surface-deep);
		box-sizing: border-box;
	}

	.preview-modes {
		--pc-fill: var(--surface-deep);
		--pc-border: var(--border);
		display: flex;
		align-self: center;
		gap: 0.25rem;
		padding: calc(0.25rem + 2px);
	}

	.preview-mode {
		min-width: 44px;
		min-height: 44px;
		padding: 0.5rem 1rem;
		border: none;
		background: transparent;
		color: var(--text);
		font-family: var(--pixel);
		font-size: 0.8rem;
		text-transform: uppercase;
		white-space: nowrap;
		cursor: pointer;
	}

	.preview-mode[aria-checked="true"] {
		background: var(--accent);
		color: var(--bg);
	}

	.preview-mode:focus-visible {
		box-shadow:
			inset 0 0 0 2px var(--text-h),
			inset 0 0 0 4px var(--bg);
	}

	.action-row {
		display: flex;
		flex-wrap: wrap;
		align-items: center;
		justify-content: space-between;
		gap: 0.75rem;
	}

	/* INFO: a wide table puts the preview and the action bar in a column
	   right of the items, stuck to the top while the items scroll. */
	@container collection-body (min-width: 720px) {
		.collection-table[data-previewing="true"] {
			display: grid;
			grid-template-columns: minmax(0, 1fr) minmax(300px, 45%);
			align-items: start;
		}

		.collection-table[data-previewing="true"] .collection-action {
			position: sticky;
			top: 0;
			bottom: auto;
		}

		.collection-table[data-previewing="true"] .collection-preview {
			width: 100%;
		}
	}

	/* INFO: a phone on its side has a narrow table but little height, so the
	   tiles take one column and the preview the rest, stuck to the top. */
	@media (orientation: landscape) and (max-height: 520px) {
		@container collection-body (min-width: 400px) {
			.collection-table[data-previewing="true"] {
				display: grid;
				grid-template-columns: minmax(8.5rem, 1fr) minmax(0, 1.6fr);
				align-items: start;
			}

			.collection-table[data-previewing="true"] .collection-action {
				position: sticky;
				top: 0;
				bottom: auto;
				gap: 0.5rem;
				padding: 0.5rem;
			}

			.collection-table[data-previewing="true"] .collection-preview {
				width: min(100%, calc((100vh - 11rem) * 4 / 3));
			}
		}
	}

	.action-info {
		display: flex;
		flex-direction: column;
		align-items: flex-start;
		gap: 0.3rem;
		min-width: 0;
	}

	.action-name {
		margin: 0;
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 1rem;
		letter-spacing: 0.06em;
		text-transform: uppercase;
		overflow-wrap: anywhere;
		color: var(--text-h);
	}

	.action-rarity {
		display: inline-flex;
		align-items: center;
		justify-content: center;
		padding: calc(0.2rem + var(--pc-width, 2px)) calc(0.35rem + var(--pc-width, 2px));
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 0.7rem;
		/* INFO: Pypx ink is taller than its 1em line box, so the vertical
		   padding starts inside the pixel-bordered fill inset (--pc-width). */
		line-height: 1;
		letter-spacing: 0.06em;
		text-transform: uppercase;
		white-space: nowrap;
		color: var(--blackCard);
		--pc-border: var(--pixel-shadow);
	}

	.action-hint,
	.action-error,
	.action-mods {
		margin: 0;
		font-family: var(--tiny);
		font-size: 0.8rem;
		color: var(--text);
	}

	.action-error {
		color: var(--danger, #ff6b6b);
	}

	.action-mods {
		display: flex;
		flex-wrap: wrap;
		gap: 0.25rem 0.75rem;
		padding: 0;
		list-style: none;
	}

	.action-primary {
		display: inline-flex;
		align-items: center;
		justify-content: center;
		gap: 0.35rem;
		min-width: 44px;
		min-height: 44px;
	}

	/* INFO: the screen sits on the dark backdrop in both themes, so the line
	   gets a theme panel to stay readable. */
	.collection-coming-soon {
		align-self: center;
		margin: auto 0;
		padding: 1.25rem 1.5rem;
		border: 2px solid var(--border);
		background: color-mix(in srgb, var(--surface) 97%, transparent);
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 1.1rem;
		letter-spacing: 0.08em;
		text-transform: uppercase;
		text-align: center;
		color: var(--text-h);
	}
</style>
