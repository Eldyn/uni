<!-- The My Collection Avatar section, the wardrobe. The landing lists the
     eight slots with the worn item and the owned count; a slot opens its
     Featured, Owned and All tiles under a strip of slot icons. A tile-icon
     toggle above the grids picks the item alone (Item) or worn by the viewer
     (Avatar). The stage shows the worn look plus any try-ons. An owned tile is
     worn and saved at once; an unowned tile is only tried on, and the action
     bar offers Buy. A save only ever sends the worn look, and leaving the
     section drops every try-on, so nothing the account does not own is saved.
     A locked swatch is a colour try-on too: it shows on the stage, the action
     bar offers its palette, and only a bought palette lets the colour into a
     save. An owned colour pick is a draft: the stage shows it, and a Save and
     Revert bar stays under the stage until it is saved or reverted. Slots
     keep the draft; leaving the wardrobe asks first (a match start does not
     wait and drops it). -->
<script lang="ts">
	import { serverNow } from "$lib/content/serverClock";
	import { onMount, tick, untrack } from "svelte";
	import BlankIcon from "$components/common/BlankIcon.svelte";
	import Modal from "$components/common/Modal.svelte";
	import CollectionTile from "$components/collection/CollectionTile.svelte";
	import { itemLabelKey, shopItemText } from "$components/shop/ItemCard.svelte";
	import AvatarStage from "$components/shop/AvatarStage.svelte";
	import ItemStage from "$components/shop/ItemStage.svelte";
	import PurchaseModal from "$components/shop/PurchaseModal.svelte";
	import ColourRow from "$components/wardrobe/ColourRow.svelte";
	import { activeSale, getCatalogue, isNew as isNewItem, slotDefault } from "$lib/avatar/catalogue";
	import {
		isPaletteBuyable,
		isPaletteOwned,
		lockedSwatchIds,
		paletteOfSwatch,
		palettePrice
	} from "$lib/avatar/palettes";
	import { defaultLoadout } from "$lib/avatar/defaultLoadout";
	import {
		blockedSlots,
		cloneLoadout,
		equip,
		SET_BLOCKED_PART_SLOTS,
		setColour,
		unequip
	} from "$lib/avatar/draftLoadout";
	import { storefrontBase } from "$lib/avatar/previewLoadout";
	import type {
		AvatarSlot,
		CatalogueItem,
		Loadout,
		Palette,
		PartSlot,
		SlotChoice,
		Swatch
	} from "$lib/avatar/types";
	import {
		hasTryOn,
		revertLockedColours,
		revertUnowned,
		tryOnLoadout,
		wearChoice
	} from "$lib/collection/avatarDraft";
	import {
		applyColourDraft,
		draftColour,
		EMPTY_COLOUR_DRAFT,
		isColourDraftDirty,
		itemDefaultColours,
		pruneColourDraft,
		resetSlotColours,
		type ColourDraft
	} from "$lib/collection/colourDraft";
	import { storeTileMode } from "$lib/collection/tileMode.svelte";
	import {
		AVATAR_SLOT_DEFS,
		OPTIONAL_SLOTS,
		type AvatarSlotDef
	} from "$lib/collection/avatarSlots";
	import {
		buildSectionItems,
		isLockedSecret,
		publicItemId,
		slotCount
	} from "$lib/collection/collectionRows";
	import { stillPreviewMode, type TileIconMode } from "$lib/shop/itemView";
	import { paletteRarity, rarityLabelColour, rarityLabelKey } from "$lib/shop/rarity";
	import { rovingFocus } from "$lib/shop/rovingFocus";
	import type { BuyFailure } from "$lib/shop/shopBackend";
	import { storeShop } from "$lib/stores/shop.svelte";
	import { storeAuth } from "$stores/auth.svelte";
	import { storeAvatar } from "$stores/avatar.svelte";
	import { storeI18n } from "$stores/i18n.svelte";
	import { storeNavigation } from "$stores/navigation.svelte";

	type Block = "featured" | "owned" | "all";
	type TryOns = Partial<Record<AvatarSlot, SlotChoice>>;
	/** A locked swatch on show in one region of one slot. */
	type ColourTryOn = { target: AvatarSlot; region: number; swatchId: string };

	/** The selection id of the None tile, which no catalogue item uses. */
	const NONE_ID = "";
	const SLOT_DEFS = AVATAR_SLOT_DEFS;
	const TILE_ICON_MODES: readonly TileIconMode[] = ["item", "avatar"];
	const TILE_ICON_STEP: Record<string, number> = {
		ArrowRight: 1,
		ArrowDown: 1,
		ArrowLeft: -1,
		ArrowUp: -1
	};

	let {
		activeSlot = null,
		onslotchange,
		onleave
	}: {
		/** The open slot, or null for the slot list. A change re-opens the view. */
		activeSlot?: AvatarSlot | null;
		/** Called when the player opens a slot or goes back to the slot list. */
		onslotchange?: (slot: AvatarSlot | null) => void;
		/** Called when the section unmounts, after the try-ons are dropped. */
		onleave?: () => void;
	} = $props();

	const catalogue = getCatalogue();
	const nowMs = serverNow();
	const sectionId = $props.id();
	const locale = $derived(storeI18n.locale);
	const guest = $derived(storeAuth.isGuest);

	// svelte-ignore state_referenced_locally
	let slot = $state<AvatarSlot | null>(activeSlot);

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

	/** The last look the server accepted. */
	let confirmed = $state<Loadout>(cloneLoadout(storeAvatar.loadout ?? defaultLoadout()));
	/** The look the account wears: the confirmed look plus the saves in flight. */
	let worn = $state<Loadout>(cloneLoadout(storeAvatar.loadout ?? defaultLoadout()));
	/** Unowned choices on show per slot; never part of a save. */
	let tryOns = $state<TryOns>({});
	/** The locked colour on show; never part of a save. */
	let colourTryOn = $state<ColourTryOn | null>(null);
	/** The owned colour picks waiting for Save. */
	let colourDraft = $state<ColourDraft>(EMPTY_COLOUR_DRAFT);
	let savingColours = $state(false);
	let colourSaveFailed = $state(false);
	/** The move the leave dialog holds back; null while the dialog is closed. */
	let pendingLeave = $state<(() => void) | null>(null);
	/** True once the player changes the look, so a late loadout never overwrites it. */
	let userEdited = $state(false);

	// INFO: the App hydrates the loadout after the session check, so a section
	// opened before that adopts the saved look for as long as it is untouched.
	$effect(() => {
		if (storeAvatar.loadout !== null && !userEdited) {
			confirmed = cloneLoadout(storeAvatar.loadout);
			worn = cloneLoadout(storeAvatar.loadout);
		}
	});

	/** The worn look with the unsaved colour picks on top. */
	const drafted = $derived(applyColourDraft(worn, colourDraft));
	const coloursDirty = $derived(isColourDraftDirty(worn, colourDraft));

	/** The drafted look with each part try-on on top, the set first. */
	const outfit = $derived.by(() => {
		let look = drafted;
		const ordered = Object.entries(tryOns).sort(([a], [b]) =>
			a === "set" ? -1 : b === "set" ? 1 : 0
		);
		for (const [target, choice] of ordered) {
			if (choice) look = wearChoice(look, target as AvatarSlot, choice);
		}
		return look;
	});
	/** The swatches from a paid palette the account does not own yet. */
	const lockedSwatches = $derived(lockedSwatchIds(catalogue.palettes, ownedIds));
	/** The locked swatches whose palette is on sale, so a tap can try them on. */
	const tryableSwatches = $derived(
		new Set(
			[...lockedSwatches].filter((swatchId) => {
				const palette = paletteOfSwatch(catalogue.palettes, swatchId);
				return palette !== undefined && palettePrice(palette) !== null;
			})
		)
	);
	/**
	 * The colour try-on on show: only while its swatch is locked and its
	 * palette is on sale, so it never lingers without a Buy path.
	 */
	const shownColour = $derived.by(() => {
		if (!colourTryOn || !lockedSwatches.has(colourTryOn.swatchId)) return null;
		const palette = paletteOfSwatch(catalogue.palettes, colourTryOn.swatchId);
		return palette && palettePrice(palette) !== null ? colourTryOn : null;
	});
	/** The stage's look: the outfit with the locked colour on show. */
	const draft = $derived(
		shownColour
			? setColour(outfit, shownColour.target, shownColour.region, shownColour.swatchId)
			: outfit
	);
	const tryingOn = $derived(hasTryOn(draft, ownedIds));
	const blocked = $derived(blockedSlots(draft, catalogue));

	let selectedId = $state<string | null>(null);
	let equipFailed = $state(false);
	let saveToken = 0;
	let confirmedToken = 0;
	let tileModeButtons = $state<HTMLButtonElement[]>([]);
	/** Set on unmount, so a purchase that settles late changes nothing. */
	let unmounted = false;

	let confirming = $state<CatalogueItem | Palette | null>(null);
	let buying = $state(false);
	let buyError = $state<BuyFailure | null>(null);
	let changedPrice = $state(0);
	const priceOverride = $derived(buyError === "price_changed" ? changedPrice : null);

	let activeIndex = $state<Record<Block, number>>({ featured: 0, owned: 0, all: 0 });

	function itemById(id: string | null | undefined): CatalogueItem | undefined {
		return id ? catalogue.items.find((item) => item.id === id) : undefined;
	}

	function wornIn(loadout: Loadout, target: AvatarSlot): string | null {
		if (target === "shape") return loadout.shape;
		return loadout.slots[target]?.item ?? null;
	}

	/** An item id as the page may show it; a locked secret's stays hidden. */
	function domIdOf(id: string | null): string | null {
		const item = itemById(id);
		return item ? publicItemId(item, ownedIds, catalogue) : id;
	}

	function paletteName(palette: Palette): string {
		return shopItemText(`shop_palette_${palette.id.replaceAll(":", "_")}`, palette.name, locale);
	}

	function slotLabel(def: AvatarSlotDef): string {
		return shopItemText(def.key, def.fallback, locale);
	}

	function itemName(item: CatalogueItem): string {
		return isLockedSecret(item, ownedIds)
			? shopItemText("collection_secret_name", "???", locale)
			: shopItemText(itemLabelKey(item.id), item.name, locale);
	}

	const rows = $derived(
		SLOT_DEFS.map((def) => ({
			def,
			label: slotLabel(def),
			count: slotCount(def.id, catalogue, ownedIds, nowMs),
			item: itemById(wornIn(worn, def.id))
		}))
	);

	const openDef = $derived(SLOT_DEFS.find((def) => def.id === slot));
	const slotBlocked = $derived(slot !== null && blocked.has(slot as PartSlot));
	const allowNone = $derived(slot !== null && OPTIONAL_SLOTS.includes(slot));
	/** The standard item of a slot that cannot be empty; it leads the Owned grid. */
	const standardId = $derived(slot === null || allowNone ? null : (slotDefault(slot)?.id ?? null));

	const blocks = $derived.by(() => {
		if (slot === null) return { featured: [], owned: [], all: [] };
		const items = buildSectionItems({
			slots: [slot],
			catalogue,
			owned: ownedIds,
			featuredIds: catalogue.curation.hero,
			nowMs
		});
		const standard = items.owned.filter((item) => item.id === standardId);
		const others = items.owned.filter((item) => item.id !== standardId);
		return { ...items, owned: [...standard, ...others] };
	});

	const draftItemId = $derived(slot === null ? null : wornIn(draft, slot));
	const wornItemId = $derived(slot === null ? null : wornIn(worn, slot));
	/** The item the action bar describes: the tapped tile, else the drafted one. */
	const focusId = $derived(selectedId ?? draftItemId ?? NONE_ID);
	const focusItem = $derived(itemById(focusId));

	/** True while the open slot shows a locked colour. */
	const tryingColour = $derived(shownColour !== null && shownColour.target === slot);
	/** The palette that sells the colour on show, while the account lacks it. */
	const colourPalette = $derived.by(() => {
		const palette = paletteOfSwatch(catalogue.palettes, shownColour?.swatchId);
		return palette && isPaletteBuyable(palette, ownedIds) ? palette : undefined;
	});
	const colourPrice = $derived(colourPalette ? (palettePrice(colourPalette) ?? 0) : 0);

	type ActionMode = "equip" | "equipped" | "buy" | "palette" | "none";
	const actionMode = $derived.by((): ActionMode => {
		if (slotBlocked) return "none";
		if (tryingColour && colourPalette) return "palette";
		if (!focusItem) return wornItemId === null ? "equipped" : "equip";
		if (isLockedSecret(focusItem, ownedIds)) return "none";
		if (!ownedIds.has(focusItem.id)) return tryingOn ? "buy" : "none";
		return wornItemId === focusItem.id ? "equipped" : "equip";
	});
	const focusPrice = $derived(
		focusItem ? (activeSale(focusItem, nowMs)?.price ?? focusItem.price) : 0
	);

	const swatches = $derived<Swatch[]>(catalogue.palettes.flatMap((palette) => palette.swatches));
	const skinHex = $derived(swatches.find((swatch) => swatch.id === draft.skin)?.hex ?? "#000000");

	const colourSlot = $derived(slot === null || slot === "shape" ? null : slot);
	const colourChoice = $derived(colourSlot === null ? undefined : draft.slots[colourSlot]);
	const colourItem = $derived(itemById(colourChoice?.item));
	/** True when the open slot's owned item shows other than its default colours. */
	const canResetColours = $derived.by(() => {
		if (colourSlot === null || tryOns[colourSlot]) return false;
		const choice = drafted.slots[colourSlot];
		if (!choice) return false;
		const defaults = itemDefaultColours(choice.item, drafted.skin);
		if (defaults === null) return false;
		return (
			defaults.length !== choice.colours.length ||
			defaults.some((colour, index) => colour !== choice.colours[index])
		);
	});
	const regionLabels = $derived(
		Array.from({ length: Math.max(1, colourItem?.regions ?? 1) }, (_, index) => index + 1).map(
			(region) => shopItemText(`wardrobe_region_${region}`, `Region ${region}`, locale)
		)
	);

	const noneLabel = $derived(shopItemText("collection_none", "None", locale));
	const backLabel = $derived(shopItemText("collection_slot_back", "All parts", locale));
	const slotsLabel = $derived(shopItemText("collection_slots_label", "Parts", locale));
	const featuredTitle = $derived(shopItemText("collection_featured", "Featured", locale));
	const ownedTitle = $derived(shopItemText("collection_owned", "Owned", locale));
	const allTitle = $derived(shopItemText("collection_all", "All", locale));
	const equipLabel = $derived(shopItemText("collection_equip", "Equip", locale));
	const equippedLabel = $derived(shopItemText("collection_equipped", "Equipped", locale));
	const buyLabel = $derived(shopItemText("collection_buy", "Buy", locale));
	const tryingOnLabel = $derived(shopItemText("collection_trying_on", "Trying on", locale));
	const paletteBuyLabel = $derived(shopItemText("collection_palette_buy", "Buy palette", locale));
	const colourTryingLabel = $derived(
		shopItemText("collection_palette_trying", "Trying this colour", locale)
	);
	const currencyName = $derived(shopItemText("shop_currency_name", "Blank", locale));
	const equipFailedText = $derived(
		shopItemText("collection_equip_failed", "Could not save your look.", locale)
	);
	const blockNote = $derived(shopItemText("wardrobe_blocked_by_set", "Blocked by set", locale));
	const guestLabel = $derived(
		shopItemText("wardrobe_register_to_customise", "Register to customise", locale)
	);
	const skinLabel = $derived(shopItemText("wardrobe_skin", "Skin", locale));
	const coloursLabel = $derived(shopItemText("wardrobe_colours", "Colours", locale));
	const lockedLabel = $derived(
		shopItemText("wardrobe_swatch_try_locked", "Locked colour: tap to try it on", locale)
	);
	const plainLockedLabel = $derived(
		shopItemText("wardrobe_swatch_locked", "Locked colour", locale)
	);
	const palettesLabel = $derived(shopItemText("wardrobe_palettes", "Palettes", locale));
	const unsavedLabel = $derived(
		shopItemText("wardrobe_colours_unsaved", "Unsaved colours", locale)
	);
	const saveColoursText = $derived(shopItemText("wardrobe_colours_save", "Save", locale));
	const saveColoursLabel = $derived(
		shopItemText("wardrobe_colours_save_label", "Save colours", locale)
	);
	const savingLabel = $derived(shopItemText("wardrobe_colours_saving", "Saving…", locale));
	const revertLabel = $derived(shopItemText("wardrobe_colours_revert", "Revert", locale));
	const resetLabel = $derived(shopItemText("wardrobe_colours_reset", "Reset to default", locale));
	const colourSaveFailedText = $derived(
		shopItemText("wardrobe_colours_save_failed", "Could not save your colours.", locale)
	);
	const leaveText = $derived(
		shopItemText("wardrobe_leave_text", "Save your colour changes before you leave?", locale)
	);
	const discardLabel = $derived(shopItemText("wardrobe_leave_discard", "Discard", locale));
	const stayLabel = $derived(shopItemText("wardrobe_leave_stay", "Keep editing", locale));
	const tileModesLabel = $derived(shopItemText("collection_tile_mode", "Tile icons", locale));
	const tileItemLabel = $derived(shopItemText("collection_tile_mode_item", "Item", locale));
	const tileAvatarLabel = $derived(shopItemText("collection_tile_mode_avatar", "Avatar", locale));

	function countText(count: { owned: number; total: number }): string {
		return shopItemText("collection_slot_count", `${count.owned}/${count.total}`, locale, count);
	}

	/** The one path into a slot or the list, for a tap and for the parent alike. */
	function applySlot(next: AvatarSlot | null): void {
		const previous = slot;
		slot = next;
		selectedId = null;
		equipFailed = false;
		activeIndex = { featured: 0, owned: 0, all: 0 };
		if (previous !== next) void restoreFocus(previous, next);
	}

	/**
	 * The button that moved the view is gone once it re-renders, so focus moves
	 * to the open slot's tab, or back to the row of the slot just left.
	 */
	async function restoreFocus(previous: AvatarSlot | null, next: AvatarSlot | null): Promise<void> {
		await tick();
		const selector =
			next !== null ? '[role="tab"][aria-selected="true"]' : `.slot-row[data-slot="${previous}"]`;
		sectionEl?.querySelector<HTMLElement>(selector)?.focus();
	}

	let sectionEl = $state<HTMLElement | null>(null);
	let slotSynced = false;

	$effect(() => {
		const next = activeSlot;
		// INFO: the first run is the mount value, which must not take focus.
		if (!slotSynced) {
			slotSynced = true;
			return;
		}
		untrack(() => applySlot(next));
	});

	function openSlot(next: AvatarSlot | null): void {
		applySlot(next);
		onslotchange?.(next);
	}

	/**
	 * Drops the try-on of a slot, and of the parts a worn item there covers,
	 * with a locked colour tried on them. A skin colour outlives a new shape.
	 */
	function dropTryOns(target: AvatarSlot, covers: readonly AvatarSlot[] = []): void {
		const next = { ...tryOns };
		delete next[target];
		for (const part of covers) delete next[part];
		tryOns = next;
		const colourTarget = colourTryOn?.target;
		if (colourTarget !== undefined && colourTarget !== "shape") {
			if (colourTarget === target || covers.includes(colourTarget)) colourTryOn = null;
		}
	}

	/**
	 * @brief Wears an owned look and saves it.
	 * Only the latest save may report: a failure goes back to the last look the
	 * server accepted, the try-ons stay on show.
	 */
	async function commit(next: Loadout): Promise<boolean> {
		const token = ++saveToken;
		userEdited = true;
		equipFailed = false;
		worn = next;

		const payload = revertLockedColours(
			revertUnowned(next, confirmed, ownedIds),
			confirmed,
			lockedSwatches
		);
		const result = await storeAvatar.save(cloneLoadout(payload));
		if (result.ok && token > confirmedToken) {
			confirmedToken = token;
			confirmed = payload;
		}
		if (token !== saveToken) return result.ok;
		if (result.ok) {
			equipFailed = false;
			return true;
		}
		worn = cloneLoadout(confirmed);
		equipFailed = true;
		if (result.code === "not_owned" || result.code === "swatch_not_owned") {
			await storeShop.fetchMine?.();
			ownedVersion++;
		}
		return false;
	}

	/**
	 * @brief Saves the drafted colours. The draft stays until the server
	 * accepts it, so a failed save loses nothing; a pick made meanwhile stays
	 * a draft.
	 */
	async function saveColours(): Promise<boolean> {
		if (savingColours) return false;
		savingColours = true;
		colourSaveFailed = false;
		const payload = applyColourDraft(worn, colourDraft);
		const ok = await commit(payload);
		savingColours = false;
		if (ok) colourDraft = pruneColourDraft(colourDraft, payload);
		else colourSaveFailed = true;
		return ok;
	}

	function revertColours(): void {
		colourDraft = EMPTY_COLOUR_DRAFT;
		colourSaveFailed = false;
		colourTryOn = null;
	}

	function resetColours(): void {
		if (colourSlot === null) return;
		colourSaveFailed = false;
		colourDraft = resetSlotColours(colourDraft, drafted, colourSlot);
	}

	/**
	 * @brief Lets a move out of the wardrobe go on, or holds it behind the
	 * unsaved-colours dialog.
	 * @return True when the caller may move now.
	 */
	export function requestLeave(proceed: () => void): boolean {
		if (!coloursDirty) return true;
		pendingLeave = proceed;
		return false;
	}

	function stay(): void {
		pendingLeave = null;
	}

	function discardAndLeave(): void {
		const proceed = pendingLeave;
		pendingLeave = null;
		revertColours();
		proceed?.();
	}

	async function saveAndLeave(): Promise<void> {
		const proceed = pendingLeave;
		pendingLeave = null;
		if (await saveColours()) proceed?.();
	}

	function tapItem(item: CatalogueItem): void {
		selectedId = item.id;
		if (isLockedSecret(item, ownedIds)) return;
		const target = item.slot as AvatarSlot;
		const covers = target === "set" ? SET_BLOCKED_PART_SLOTS : [];
		if (!ownedIds.has(item.id)) {
			userEdited = true;
			equipFailed = false;
			const tried = tryOnLoadout(outfit, item, ownedIds);
			const choice = target === "shape" ? { item: item.id, colours: [] } : tried.slots[target];
			if (!choice) return;
			dropTryOns(target, covers);
			tryOns = { ...tryOns, [target]: choice };
			return;
		}
		dropTryOns(target, covers);
		if (wornIn(worn, target) === item.id) return;
		void commit(equip(worn, catalogue, item));
	}

	function tapNone(): void {
		selectedId = NONE_ID;
		if (slot === null || slot === "shape") return;
		dropTryOns(slot);
		if (wornIn(worn, slot) === null) return;
		void commit(unequip(worn, slot));
	}

	function pickColour(target: AvatarSlot, region: number, swatchId: string): void {
		if (colourTryOn?.target === target && colourTryOn.region === region) colourTryOn = null;
		const tried = tryOns[target];
		if (target !== "shape" && tried) {
			const next = setColour(outfit, target, region, swatchId).slots[target];
			if (next) tryOns = { ...tryOns, [target]: next };
			return;
		}
		userEdited = true;
		colourSaveFailed = false;
		colourDraft = draftColour(colourDraft, drafted, target, region, swatchId);
	}

	/**
	 * @brief Saves a colour from a just-bought palette, and moves a draft of
	 * the same region along, so the draft never hides the bought colour.
	 */
	function commitBoughtColour(target: AvatarSlot, region: number, swatchId: string): void {
		const entry = target === "shape" ? undefined : colourDraft.slots[target];
		const drafting =
			target === "shape"
				? colourDraft.skin !== undefined
				: entry !== undefined && entry.item === worn.slots[target]?.item;
		if (drafting) colourDraft = draftColour(colourDraft, drafted, target, region, swatchId);
		void commit(setColour(worn, target, region, swatchId));
	}

	/** Shows a locked swatch on the stage; only buying its palette saves it. */
	function tryColour(target: AvatarSlot, region: number, swatchId: string): void {
		equipFailed = false;
		colourTryOn = { target, region, swatchId };
	}

	function sameColour(a: ColourTryOn | null, b: ColourTryOn): boolean {
		return a?.target === b.target && a.region === b.region && a.swatchId === b.swatchId;
	}

	function isPalette(entry: CatalogueItem | Palette): entry is Palette {
		return "swatches" in entry;
	}

	function runAction(): void {
		if (actionMode === "palette" && colourPalette) {
			buyError = null;
			confirming = colourPalette;
		} else if (actionMode === "buy" && focusItem) {
			buyError = null;
			confirming = focusItem;
		} else if (actionMode === "equip") {
			if (focusItem) tapItem(focusItem);
			else tapNone();
		}
	}

	/**
	 * CONFIRM: buy the item, wear the tried-on choice and save the look. A
	 * bought palette sends the tried colour through the owned-colour path.
	 */
	async function confirmPurchase(shownPrice: number): Promise<void> {
		const entry = confirming;
		if (!entry || buying) return;

		buying = true;
		const result = await storeShop.buy(entry.id, shownPrice);
		buying = false;

		if (!result.ok) {
			buyError = result.reason;
			if (result.reason === "price_changed") changedPrice = result.price;
			return;
		}
		ownedVersion++;
		confirming = null;
		if (isPalette(entry)) {
			const colour = colourTryOn;
			if (!colour || paletteOfSwatch(catalogue.palettes, colour.swatchId)?.id !== entry.id) {
				return;
			}
			// INFO: an owned set that still lacks the palette keeps the colour
			// a try-on and resyncs, so worn never holds a locked swatch. A
			// colour changed or a section left during the resync stays unsaved.
			if (lockedSwatches.has(colour.swatchId)) {
				try {
					await storeShop.fetchMine?.();
				} catch {
					// WARN: a failed resync leaves the colour a try-on.
				}
				if (unmounted) return;
				ownedVersion++;
				if (!sameColour(colourTryOn, colour)) return;
				if (lockedSwatches.has(colour.swatchId)) return;
			}
			if (colourTryOn?.target === colour.target && colourTryOn.region === colour.region) {
				colourTryOn = null;
			}
			commitBoughtColour(colour.target, colour.region, colour.swatchId);
			return;
		}
		const item = entry;
		const target = item.slot as AvatarSlot;
		const choice = tryOns[target];
		dropTryOns(target);
		if (choice?.item === item.id) await commit(wearChoice(worn, target, choice));
	}

	function closeConfirm(): void {
		confirming = null;
		buyError = null;
	}

	/** The nav's Back: closes an open purchase modal; true when it did. */
	export function back(): boolean {
		if (!confirming) return false;
		closeConfirm();
		return true;
	}

	function registerFromCollection(): void {
		closeConfirm();
		storeNavigation.gotoAuth("register");
	}

	function isTabStop(block: Block, index: number, length: number): boolean {
		return index === Math.min(activeIndex[block], length - 1);
	}

	/** The tile-icon radios: one tab stop, the arrows wrap and pick at once. */
	function moveTileMode(event: KeyboardEvent, index: number): void {
		let next: number;
		if (event.key === "Home") next = 0;
		else if (event.key === "End") next = TILE_ICON_MODES.length - 1;
		else if (event.key in TILE_ICON_STEP) {
			next = (index + TILE_ICON_STEP[event.key] + TILE_ICON_MODES.length) % TILE_ICON_MODES.length;
		} else return;

		event.preventDefault();
		storeTileMode.mode = TILE_ICON_MODES[next];
		tileModeButtons[next]?.focus();
	}

	onMount(() => {
		// INFO: a match start never waits for a dialog; its move goes through.
		storeNavigation.setLeaveGuard((to) =>
			to === "game" ? true : requestLeave(() => storeNavigation.goto(to))
		);
		if (!guest) {
			// INFO: the deep-link fallback; the App's hydration is the primary path.
			if (storeAvatar.loadout === null && storeAvatar.status === "idle") {
				void storeAvatar.fetchMine();
			}
			if (storeShop.status === "idle") {
				void storeShop.fetchMine?.()?.then(() => ownedVersion++);
			}
		}
		return () => {
			unmounted = true;
			tryOns = {};
			colourTryOn = null;
			storeNavigation.setLeaveGuard(null);
			onleave?.();
		};
	});
</script>

{#snippet tile(item: CatalogueItem, block: Block, index: number, length: number)}
	<CollectionTile
		{item}
		viewer={worn}
		owned={ownedIds.has(item.id)}
		equipped={wornItemId === item.id}
		selected={selectedId === item.id}
		isNew={isNewItem(item, nowMs)}
		{nowMs}
		tabStop={isTabStop(block, index, length)}
		disabled={slotBlocked}
		isDefault={item.id === standardId}
		iconMode={storeTileMode.mode}
		onselect={() => tapItem(item)}
	/>
{/snippet}

{#snippet itemList(block: Block, items: CatalogueItem[], withNone: boolean)}
	{@const length = items.length + (withNone ? 1 : 0)}
	<div
		class={block === "featured" ? "collection-row" : "collection-grid"}
		role="list"
		aria-labelledby="{sectionId}-{block}"
		{@attach rovingFocus({
			selector: "button",
			grid: block !== "featured",
			onactive: (index) => (activeIndex[block] = index)
		})}
	>
		{#if withNone}
			<div class="collection-slot" role="listitem">
				<button
					type="button"
					class="none-tile"
					data-equipped={wornItemId === null ? "true" : "false"}
					aria-pressed={selectedId === NONE_ID}
					tabindex={isTabStop(block, 0, length) ? 0 : -1}
					disabled={slotBlocked}
					onclick={tapNone}
				>
					<span class="none-art" aria-hidden="true">
						<span class="pixelart-icons-font-close"></span>
					</span>
					<span class="none-name">{noneLabel}</span>
				</button>
			</div>
		{/if}
		{#each items as item, index (item.id)}
			<div class="collection-slot" role="listitem">
				{@render tile(item, block, index + (withNone ? 1 : 0), length)}
			</div>
		{/each}
	</div>
{/snippet}

{#if guest}
	<p class="avatar-guest">{guestLabel}</p>
{:else}
	<div class="avatar-section" data-slot={slot ?? "list"} bind:this={sectionEl}>
		<div class="avatar-layout">
			<div class="avatar-side">
				<div class="avatar-stage-band">
					<div class="avatar-stage-box" data-equipped={domIdOf(draftItemId)}>
						<AvatarStage loadout={draft} />
					</div>
					{#if coloursDirty || savingColours || colourSaveFailed}
						<div class="colour-draft-bar" data-state={savingColours ? "saving" : "dirty"}>
							<p class="colour-draft-status" role="status">
								{#if coloursDirty}
									<span class="colour-draft-dot" aria-hidden="true"></span>
									<span>{unsavedLabel}</span>
								{/if}
							</p>
							{#if colourSaveFailed}
								<p class="colour-draft-error" role="alert">{colourSaveFailedText}</p>
							{/if}
							<div class="colour-draft-actions">
								<button
									type="button"
									class="btn-secondary colour-draft-button"
									disabled={savingColours || !coloursDirty}
									onclick={revertColours}
								>
									{revertLabel}
								</button>
								{#if savingColours}
									<button type="button" class="btn colour-draft-button" disabled>
										{savingLabel}
									</button>
								{:else}
									<button
										type="button"
										class="btn colour-draft-button"
										aria-label={saveColoursLabel}
										disabled={!coloursDirty}
										onclick={() => void saveColours()}
									>
										{saveColoursText}
									</button>
								{/if}
							</div>
						</div>
					{/if}
				</div>

				{#if slot !== null}
					<div class="slot-colours">
						{#if slot === "shape"}
							<ColourRow
								regions={1}
								colours={[draft.skin]}
								palettes={catalogue.palettes}
								locked={lockedSwatches}
								tryable={tryableSwatches}
								{lockedLabel}
								{plainLockedLabel}
								paletteLabel={palettesLabel}
								{noneLabel}
								allowReset={false}
								onlocked={(swatchId) => tryColour("shape", 0, swatchId)}
								regionLabels={[skinLabel]}
								label={skinLabel}
								onpick={(_region, swatchId) => pickColour("shape", 0, swatchId)}
							/>
						{:else if colourSlot && colourItem && colourItem.regions > 0 && colourItem.tint !== "none"}
							{@const target = colourSlot}
							<ColourRow
								regions={colourItem.regions}
								colours={colourChoice?.colours ?? []}
								palettes={catalogue.palettes}
								locked={lockedSwatches}
								tryable={tryableSwatches}
								{lockedLabel}
								{plainLockedLabel}
								paletteLabel={palettesLabel}
								{noneLabel}
								onlocked={(swatchId, region) => tryColour(target, region, swatchId)}
								{regionLabels}
								label={coloursLabel}
								skinFirst={target === "motif"}
								{skinHex}
								{skinLabel}
								onpick={(region, swatchId) => pickColour(target, region, swatchId)}
							/>
							{#if canResetColours}
								<button type="button" class="btn-secondary colour-reset" onclick={resetColours}>
									<span class="pixelart-icons-font-reload" aria-hidden="true"></span>
									<span>{resetLabel}</span>
								</button>
							{/if}
						{/if}
					</div>

					<div class="slot-action">
						<div class="action-info">
							{#if actionMode === "palette" && colourPalette}
								{@const rarity = paletteRarity(colourPalette)}
								<p class="action-name">{paletteName(colourPalette)}</p>
								<span
									class="action-rarity pixel-bordered"
									style="--pc-fill: {rarityLabelColour(rarity)}"
								>
									{shopItemText(rarityLabelKey(rarity), rarity, locale)}
								</span>
							{:else}
								<p class="action-name">{focusItem ? itemName(focusItem) : noneLabel}</p>
								{#if focusItem && !isLockedSecret(focusItem, ownedIds)}
									<span
										class="action-rarity pixel-bordered"
										style="--pc-fill: {rarityLabelColour(focusItem.rarity)}"
									>
										{shopItemText(rarityLabelKey(focusItem.rarity), focusItem.rarity, locale)}
									</span>
								{:else if focusItem?.secret}
									<p class="action-hint">{focusItem.secret.hint}</p>
								{/if}
							{/if}
							{#if tryingColour}
								<span class="action-trying">{colourTryingLabel}</span>
							{:else if actionMode === "buy"}
								<span class="action-trying">{tryingOnLabel}</span>
							{/if}
						</div>
						{#if actionMode === "palette"}
							<button
								type="button"
								class="btn action-primary"
								aria-label="{paletteBuyLabel}, {colourPrice} {currencyName}"
								onclick={runAction}
							>
								<span>{paletteBuyLabel}</span>
								<BlankIcon />
								<span>{colourPrice}</span>
							</button>
						{:else if actionMode === "buy"}
							<button
								type="button"
								class="btn action-primary"
								aria-label="{buyLabel}, {focusPrice} {currencyName}"
								onclick={runAction}
							>
								<span>{buyLabel}</span>
								<BlankIcon />
								<span>{focusPrice}</span>
							</button>
						{:else if actionMode === "equip"}
							<button type="button" class="btn action-primary" onclick={runAction}>
								{equipLabel}
							</button>
						{:else if actionMode === "equipped"}
							<button type="button" class="btn-secondary action-primary" disabled>
								{equippedLabel}
							</button>
						{/if}
					</div>
				{/if}
			</div>

			<div class="avatar-main">
				{#if slot === null}
					<ul class="slot-list">
						{#each rows as row (row.def.id)}
							<li>
								<button
									type="button"
									class="slot-row"
									data-slot={row.def.id}
									onclick={() => openSlot(row.def.id)}
								>
									<span class="slot-row-thumb" aria-hidden="true">
										{#if row.item}
											<span
												class="slot-row-art"
												data-thumb-id={publicItemId(row.item, ownedIds, catalogue)}
											>
												<ItemStage
													item={row.item}
													viewer={worn}
													owned={true}
													mode={stillPreviewMode(row.item)}
													decorative
												/>
											</span>
										{:else}
											<span class="slot-row-none pixelart-icons-font-close"></span>
										{/if}
									</span>
									<span class="slot-row-text">
										<span class="slot-row-name">{row.label}</span>
										<span class="slot-row-worn">
											{row.item ? itemName(row.item) : noneLabel}
										</span>
									</span>
									{#if blocked.has(row.def.id as PartSlot)}
										<span class="slot-row-note">{blockNote}</span>
									{/if}
									<span class="slot-row-count">{countText(row.count)}</span>
									<span class="pixelart-icons-font-chevron-right" aria-hidden="true"></span>
								</button>
							</li>
						{/each}
					</ul>
				{:else}
					<div class="slot-nav">
						<button type="button" class="slot-back" onclick={() => openSlot(null)}>
							<span class="pixelart-icons-font-chevron-left" aria-hidden="true"></span>
							<span>{backLabel}</span>
						</button>
						<div
							class="slot-strip"
							role="tablist"
							aria-label={slotsLabel}
							{@attach rovingFocus({ selector: '[role="tab"]', onactive: () => {} })}
						>
							{#each SLOT_DEFS as def (def.id)}
								<button
									type="button"
									role="tab"
									class="slot-icon"
									id="{sectionId}-tab-{def.id}"
									aria-controls="{sectionId}-panel"
									aria-selected={def.id === slot}
									aria-label={slotLabel(def)}
									title={slotLabel(def)}
									tabindex={def.id === slot ? 0 : -1}
									onclick={() => openSlot(def.id)}
								>
									<span class="pixelart-icons-font-{def.glyph}" aria-hidden="true"></span>
								</button>
							{/each}
						</div>
					</div>

					<div
						class="slot-panel"
						role="tabpanel"
						id="{sectionId}-panel"
						aria-labelledby="{sectionId}-tab-{slot}"
					>
						{#if openDef}
							<h2 class="slot-title">{slotLabel(openDef)}</h2>
						{/if}

						<div class="tile-mode pixel-bordered" role="radiogroup" aria-label={tileModesLabel}>
							{#each TILE_ICON_MODES as entry, index (entry)}
								<button
									type="button"
									class="tile-mode-option"
									role="radio"
									aria-checked={storeTileMode.mode === entry}
									tabindex={storeTileMode.mode === entry ? 0 : -1}
									bind:this={tileModeButtons[index]}
									onclick={() => (storeTileMode.mode = entry)}
									onkeydown={(event) => moveTileMode(event, index)}
								>
									{entry === "item" ? tileItemLabel : tileAvatarLabel}
								</button>
							{/each}
						</div>

						{#if equipFailed}
							<p class="slot-error" role="alert">{equipFailedText}</p>
						{/if}
						{#if slotBlocked}
							<p class="slot-blocked">{blockNote}</p>
						{/if}

						{#key slot}
							{#if blocks.featured.length > 0}
								<section class="collection-block" aria-labelledby="{sectionId}-featured">
									<h3 class="collection-heading" id="{sectionId}-featured">{featuredTitle}</h3>
									{@render itemList("featured", blocks.featured, false)}
								</section>
							{/if}

							<section class="collection-block" aria-labelledby="{sectionId}-owned">
								<h3 class="collection-heading" id="{sectionId}-owned">{ownedTitle}</h3>
								{@render itemList("owned", blocks.owned, allowNone)}
							</section>

							<section class="collection-block" aria-labelledby="{sectionId}-all">
								<h3 class="collection-heading" id="{sectionId}-all">{allTitle}</h3>
								{@render itemList("all", blocks.all, false)}
							</section>
						{/key}
					</div>
				{/if}
			</div>
		</div>
	</div>
{/if}

{#if pendingLeave}
	<Modal open={true} ariaLabel={unsavedLabel} onclose={stay}>
		<div class="leave-dialog">
			<h2 class="leave-title">{unsavedLabel}</h2>
			<p class="leave-text">{leaveText}</p>
			<div class="leave-actions">
				<button type="button" class="btn-secondary leave-button" onclick={stay}>
					{stayLabel}
				</button>
				<button type="button" class="btn-secondary leave-button" onclick={discardAndLeave}>
					{discardLabel}
				</button>
				<button
					type="button"
					class="btn leave-button"
					aria-label={saveColoursLabel}
					onclick={() => void saveAndLeave()}
				>
					{saveColoursText}
				</button>
			</div>
		</div>
	</Modal>
{/if}

{#if confirming}
	<PurchaseModal
		item={confirming}
		owned={isPalette(confirming)
			? isPaletteOwned(confirming, ownedIds)
			: ownedIds.has(confirming.id)}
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
	/* INFO: the section fills its pane so the wide layout can centre the stage
	   in the space it has, and reads as a size container for that height. The
	   tile lists draw past it, and the screen scrolls them. */
	.avatar-section {
		container: avatar-section / size;
		display: flex;
		flex: 1 1 auto;
		flex-direction: column;
		min-width: 0;
	}

	.avatar-guest {
		margin: 0;
		padding: 2rem 1rem;
		font-family: var(--tiny);
		text-align: center;
		color: var(--backdrop-text);
	}

	/* INFO: portrait stacks one column; the side box dissolves so the stage
	   sticks to the top and the action bar to the bottom of the section. */
	.avatar-layout {
		display: flex;
		flex: 1 1 auto;
		flex-direction: column;
		gap: 1rem;
		min-width: 0;
	}

	.avatar-side {
		display: contents;
	}

	/* INFO: in portrait the stage sticks to the top of the scrolling tiles.
	   The band is a spacer only: the stage stays transparent, so the screen's
	   own backdrop shows behind the avatar. */
	.avatar-stage-band {
		position: sticky;
		top: -1rem;
		z-index: 2;
		order: 0;
		margin-top: -1rem;
		padding-top: 1rem;
		padding-bottom: 1.25rem;
	}

	.avatar-stage-box {
		height: 38vh;
		height: 38svh;
		min-height: 12rem;
	}

	.avatar-main,
	.slot-panel {
		display: flex;
		flex-direction: column;
		gap: 1rem;
		min-width: 0;
	}

	.avatar-main {
		order: 2;
	}

	/* INFO: in portrait the colours sit right under the sticky stage, above
	   the tile grids, so a pick never needs a scroll past every tile. */
	.slot-colours {
		order: 1;
		flex: 0 0 auto;
		min-width: 0;
	}

	.slot-colours:empty {
		display: none;
	}

	.colour-reset {
		display: inline-flex;
		align-items: center;
		gap: 0.35rem;
		align-self: flex-start;
		min-height: 44px;
		margin-top: 0.5rem;
	}

	/* INFO: the bar lives in the stage band, so in portrait it sticks with
	   the stage and stays in view while the tiles scroll under it. */
	.colour-draft-bar {
		display: flex;
		flex-wrap: wrap;
		align-items: center;
		justify-content: space-between;
		gap: 0.5rem 0.75rem;
		margin-top: 0.5rem;
		padding: 0.5rem 0.75rem;
		border: 2px solid var(--accent);
		background: color-mix(in srgb, var(--surface) 97%, transparent);
	}

	.colour-draft-status,
	.colour-draft-error {
		display: flex;
		align-items: center;
		gap: 0.4rem;
		margin: 0;
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 0.8rem;
		letter-spacing: 0.06em;
		text-transform: uppercase;
		color: var(--text-h);
	}

	.colour-draft-error {
		flex-basis: 100%;
		order: 3;
		font-family: var(--tiny);
		font-weight: 400;
		text-transform: none;
		letter-spacing: 0;
		color: var(--danger, #ff6b6b);
	}

	.colour-draft-dot {
		width: 8px;
		height: 8px;
		background: var(--accent);
		box-shadow: 0 0 0 2px var(--pixel-shadow);
	}

	.colour-draft-actions {
		display: flex;
		gap: 0.5rem;
		margin-left: auto;
	}

	.colour-draft-button {
		min-width: 44px;
		min-height: 44px;
	}

	.leave-dialog {
		display: flex;
		flex-direction: column;
		gap: 0.75rem;
		max-width: 26rem;
	}

	.leave-title {
		margin: 0;
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 1.1rem;
		letter-spacing: 0.08em;
		text-transform: uppercase;
		color: var(--text-h);
	}

	.leave-text {
		margin: 0;
		font-family: var(--tiny);
		font-size: 0.9rem;
		color: var(--text);
	}

	.leave-actions {
		display: flex;
		flex-wrap: wrap;
		justify-content: flex-end;
		gap: 0.5rem;
	}

	.leave-button {
		min-width: 44px;
		min-height: 44px;
	}

	.slot-action {
		position: sticky;
		bottom: 0;
		z-index: 2;
		order: 3;
		display: flex;
		flex-wrap: wrap;
		align-items: center;
		justify-content: space-between;
		gap: 0.75rem;
		min-width: 0;
		padding: 0.75rem;
		border: 2px solid var(--border);
		/* INFO: not fully opaque on purpose: Chrome culls the backdrop canvas
		   under an opaque layer at a wrong offset and leaves a flat hole. */
		background: color-mix(in srgb, var(--surface) 97%, transparent);
	}

	@container avatar-section (min-width: 640px) {
		.avatar-layout {
			display: grid;
			grid-template-columns: minmax(0, 1fr) minmax(16rem, 38%);
			align-items: start;
		}

		/* INFO: the side takes the pane's height and centres the stage in it,
		   instead of letting the stage sit at the top of the column with empty
		   room below. A tall tile list keeps it shorter than the row, so it
		   still sticks while the list scrolls. */
		.avatar-side {
			position: sticky;
			top: 0;
			grid-column: 2;
			grid-row: 1;
			display: flex;
			flex-direction: column;
			justify-content: center;
			justify-content: safe center;
			gap: 0.75rem;
			height: 100cqh;
		}

		.avatar-main {
			grid-column: 1;
			grid-row: 1;
		}

		.avatar-stage-band {
			position: static;
			margin-top: 0;
			padding: 0;
		}

		.avatar-stage-box {
			position: relative;
			height: min(50vh, 28rem);
		}

		.slot-action {
			position: static;
		}

		/* INFO: a phone on its side has little height, so the side column
		   scrolls inside the pane instead of pushing the page down; the stage
		   and the Buy bar stay one scroll away. */
		@media (orientation: landscape) and (max-height: 520px) {
			.avatar-side {
				justify-content: flex-start;
				overflow-y: auto;
				overscroll-behavior: contain;
				padding-right: 0.25rem;
				scrollbar-width: thin;
			}

			.avatar-stage-box {
				height: min(38vh, 12rem);
			}
		}
	}

	.action-info {
		display: flex;
		flex: 1 1 9rem;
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

	.action-trying {
		font-family: var(--tiny);
		font-size: 0.8rem;
		color: var(--accent);
	}

	.action-hint {
		margin: 0;
		font-family: var(--tiny);
		font-size: 0.8rem;
		color: var(--text);
	}

	.action-primary {
		display: inline-flex;
		align-items: center;
		justify-content: center;
		gap: 0.35rem;
		min-width: 44px;
		min-height: 44px;
	}

	.slot-list {
		display: flex;
		flex-direction: column;
		gap: 0.5rem;
		margin: 0;
		padding: 0;
		list-style: none;
	}

	.slot-row {
		display: flex;
		align-items: center;
		gap: 0.75rem;
		width: 100%;
		min-height: 44px;
		padding: 0.5rem 0.75rem;
		border: 2px solid var(--border);
		background: var(--surface);
		color: var(--text);
		text-align: left;
		cursor: pointer;
	}

	.slot-row:hover {
		border-color: var(--accent);
	}

	.slot-row:focus-visible {
		outline: 2px solid var(--accent);
		outline-offset: -6px;
	}

	.slot-row-thumb {
		position: relative;
		display: grid;
		flex: 0 0 auto;
		place-items: center;
		width: 3.5rem;
		aspect-ratio: 1;
		border: 2px solid var(--border);
		background: var(--surface-deep);
		overflow: hidden;
		image-rendering: pixelated;
	}

	.slot-row-art {
		position: absolute;
		inset: 0;
	}

	.slot-row-art :global(.item-stage) {
		border: none;
		background-color: transparent;
	}

	.slot-row-none {
		font-size: 1.25rem;
		color: var(--text);
	}

	.slot-row-text {
		display: flex;
		flex: 1;
		flex-direction: column;
		gap: 0.15rem;
		min-width: 0;
	}

	.slot-row-name {
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 0.95rem;
		letter-spacing: 0.06em;
		text-transform: uppercase;
		color: var(--text-h);
	}

	.slot-row-worn,
	.slot-row-note {
		overflow: hidden;
		font-family: var(--tiny);
		font-size: 0.8rem;
		text-overflow: ellipsis;
		white-space: nowrap;
	}

	.slot-row-note {
		color: var(--danger, #ff6b6b);
	}

	.slot-row-count {
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 0.85rem;
		color: var(--accent);
	}

	.slot-nav {
		display: flex;
		flex-wrap: wrap;
		align-items: center;
		gap: 0.5rem;
	}

	.slot-back {
		display: inline-flex;
		align-items: center;
		gap: 0.3rem;
		min-height: 44px;
		padding: 0 0.75rem;
		border: 2px solid var(--border);
		background: var(--surface-deep);
		color: var(--text-h);
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 0.8rem;
		letter-spacing: 0.06em;
		text-transform: uppercase;
		cursor: pointer;
	}

	/* INFO: the strip scrolls inside itself, so the page never scrolls sideways. */
	.slot-strip {
		display: flex;
		flex: 1 1 0;
		gap: 0.375rem;
		min-width: 0;
		overflow-x: auto;
		overscroll-behavior-x: contain;
		scrollbar-width: thin;
	}

	.slot-icon {
		display: grid;
		flex: 0 0 auto;
		place-items: center;
		width: 44px;
		height: 44px;
		padding: 0;
		border: 2px solid var(--border);
		background: var(--surface-deep);
		color: var(--text);
		font-size: 1.25rem;
		cursor: pointer;
	}

	.slot-icon[aria-selected="true"] {
		border-color: var(--accent);
		background: var(--accent-bg);
		color: var(--accent-h);
	}

	.slot-back:focus-visible,
	.slot-icon:focus-visible {
		outline: 2px solid var(--accent);
		outline-offset: -6px;
	}

	.slot-title,
	.collection-heading {
		margin: 0;
		font-family: var(--pypx);
		font-weight: 800;
		letter-spacing: 0.08em;
		text-transform: uppercase;
		overflow-wrap: anywhere;
		color: var(--backdrop-text-h);
	}

	.slot-title {
		font-size: 1.25rem;
	}

	.collection-heading {
		font-size: 1.05rem;
	}

	.tile-mode {
		--pc-fill: var(--surface-deep);
		--pc-border: var(--border);

		display: flex;
		align-self: flex-start;
		gap: 0.25rem;
		padding: calc(0.25rem + 2px);
	}

	.tile-mode-option {
		min-width: 44px;
		min-height: 44px;
		padding: 0.5rem 1rem;
		border: none;
		background: transparent;
		color: var(--text);
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 0.8rem;
		letter-spacing: 0.06em;
		text-transform: uppercase;
		white-space: nowrap;
		cursor: pointer;
		transition: background-color 0.12s ease;
	}

	.tile-mode-option[aria-checked="true"] {
		background: var(--accent);
		color: var(--bg);
	}

	/* INFO: the accent fill of the checked option hides the global inset ring,
	   so two rings in text and page colour stay visible on both options. */
	.tile-mode-option:focus-visible {
		box-shadow:
			inset 0 0 0 2px var(--text-h),
			inset 0 0 0 4px var(--bg);
	}

	.tile-mode-option:hover:not([aria-checked="true"]) {
		color: var(--accent);
	}

	.slot-error,
	.slot-blocked {
		margin: 0;
		font-family: var(--tiny);
		font-size: 0.9rem;
	}

	.slot-error {
		color: var(--backdrop-danger);
	}

	.slot-blocked {
		color: var(--backdrop-text);
	}

	.collection-block {
		display: flex;
		flex-direction: column;
		gap: 0.75rem;
		min-width: 0;
	}

	.collection-grid {
		display: grid;
		grid-template-columns: repeat(auto-fill, minmax(7.5rem, 1fr));
		gap: 0.75rem;
	}

	/* INFO: the row scrolls inside itself, so the page never scrolls sideways. */
	.collection-row {
		display: grid;
		grid-auto-flow: column;
		grid-auto-columns: 7.5rem;
		gap: 0.75rem;
		padding: 0.25rem 0.125rem 0.5rem;
		overflow-x: auto;
		overscroll-behavior-x: contain;
		scroll-snap-type: x mandatory;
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

	.none-tile {
		display: flex;
		flex-direction: column;
		width: 100%;
		min-height: 44px;
		padding: 0;
		border: 2px solid var(--border);
		background: var(--surface-deep);
		color: var(--text);
		cursor: pointer;
		clip-path: none;
	}

	.none-tile[data-equipped="true"] {
		border-color: var(--greenCard);
	}

	.none-tile[aria-pressed="true"] {
		border-color: var(--accent);
	}

	.none-tile:disabled {
		cursor: not-allowed;
		filter: grayscale(1) brightness(0.7);
	}

	.none-tile:focus-visible {
		outline: 2px solid var(--accent);
		outline-offset: -6px;
	}

	.none-art {
		display: grid;
		place-items: center;
		width: 100%;
		aspect-ratio: 1;
		font-size: 2rem;
	}

	.none-name {
		padding: 0.25rem 0.3rem 0.3rem;
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 0.75rem;
		letter-spacing: 0.04em;
		text-transform: uppercase;
		color: var(--text-h);
	}

	@media (prefers-reduced-motion: reduce) {
		.collection-row {
			scroll-behavior: auto;
		}

		.tile-mode-option {
			transition: none;
		}
	}
</style>
