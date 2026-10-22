<!-- The Wardrobe screen: the live draft on the 3D stage on the left, the owned
     items per slot and their colours on the right, and Discard Changes (only
     for a changed draft) / SAVE in the header. A worn set blocks the part slots
     it covers, and leaving to another screen with unsaved changes asks first.
     Guests get a register prompt instead. -->
<script lang="ts">
	import { onMount } from "svelte";
	import AvatarStage from "$components/shop/AvatarStage.svelte";
	import ShopBackdrop from "$components/shop/ShopBackdrop.svelte";
	import { HOME_BACKGROUND_HINT_CSS } from "$lib/shaders/homePalette";
	import SlotTabs from "$components/shop/SlotTabs.svelte";
	import Modal from "$components/common/Modal.svelte";
	import ColourRow from "$components/wardrobe/ColourRow.svelte";
	import SlotPicker, { wardrobeText } from "$components/wardrobe/SlotPicker.svelte";
	import { getCatalogue } from "$lib/avatar/catalogue";
	import { defaultLoadout } from "$lib/avatar/defaultLoadout";
	import {
		blockedSlots,
		cloneLoadout,
		equip,
		isDirty,
		setColour,
		unequip
	} from "$lib/avatar/draftLoadout";
	import type { AvatarSlot, CatalogueItem, Loadout, PartSlot, Swatch } from "$lib/avatar/types";
	import { storeShop } from "$lib/stores/shop.svelte";
	import { storeAuth } from "$stores/auth.svelte";
	import { storeAvatar } from "$stores/avatar.svelte";
	import { storeI18n } from "$stores/i18n.svelte";
	import { storeNavigation } from "$stores/navigation.svelte";
	import type { AppScreen } from "$stores/navigation.svelte";

	interface TabDef {
		id: AvatarSlot;
		key: string;
		fallback: string;
	}

	const TAB_DEFS: TabDef[] = [
		{ id: "shape", key: "wardrobe_tab_shape", fallback: "Shape" },
		{ id: "eyes", key: "wardrobe_tab_eyes", fallback: "Eyes" },
		{ id: "mouth", key: "wardrobe_tab_mouth", fallback: "Mouth" },
		{ id: "head_top", key: "wardrobe_tab_hat", fallback: "Hat" },
		{ id: "mask", key: "wardrobe_tab_mask", fallback: "Mask" },
		{ id: "bodywear", key: "wardrobe_tab_body", fallback: "Body" },
		{ id: "set", key: "wardrobe_tab_set", fallback: "Set" },
		{ id: "motif", key: "wardrobe_tab_motif", fallback: "Motif" }
	];

	/** Slots a wearer may empty; shape, eyes and mouth always keep a starter. */
	const OPTIONAL_SLOTS: readonly AvatarSlot[] = ["head_top", "mask", "bodywear", "set", "motif"];

	let {
		initialSlot = null
	}: {
		/** The slot the editor starts on; the hub passes the category's slot. */
		initialSlot?: AvatarSlot | null;
	} = $props();

	const catalogue = getCatalogue();
	const locale = $derived(storeI18n.locale);
	const guest = $derived(storeAuth.isGuest);

	const saved = $derived<Loadout>(storeAvatar.loadout ?? defaultLoadout());
	let draft = $state<Loadout>(cloneLoadout(storeAvatar.loadout ?? defaultLoadout()));
	/** True once the player changes the draft, so a late loadout never overwrites it. */
	let userEdited = $state(false);

	// INFO: the App hydrates the loadout after the session check, so a wardrobe
	// opened before that adopts the saved look for as long as the draft is untouched.
	$effect(() => {
		if (storeAvatar.loadout !== null && !userEdited) {
			draft = cloneLoadout(storeAvatar.loadout);
		}
	});

	// INFO: a prop is a one-shot start value; later slot changes stay local.
	// svelte-ignore state_referenced_locally
	let activeTab = $state<AvatarSlot>(initialSlot ?? "shape");
	let confirmOpen = $state(false);
	let pendingScreen: AppScreen | null = null;
	let leaving = false;
	/** The server's code for the last rejected save, or null when it went through. */
	let saveError = $state<string | null>(null);

	/** The English line for a rejected save, keyed by the server's error code. */
	const SAVE_FAILURE_TEXT: Record<string, [key: string, fallback: string]> = {
		not_owned: ["wardrobe_error_not_owned", "An item in this look is no longer yours."],
		swatch_not_owned: [
			"wardrobe_error_swatch_not_owned",
			"A colour in this look is no longer yours."
		],
		network: ["wardrobe_error_network", "Could not reach the server. Try again."]
	};

	/** A save rejection naming an item or colour the account no longer owns. */
	function namesUnowned(code: string): boolean {
		return code === "not_owned" || code === "swatch_not_owned";
	}

	const dirty = $derived(isDirty(draft, saved));
	const blocked = $derived(blockedSlots(draft, catalogue));
	const slotBlocked = $derived(blocked.has(activeTab as PartSlot));
	const allowNone = $derived(OPTIONAL_SLOTS.includes(activeTab));

	const ownedIds = $derived.by(() => {
		const ids = new Set<string>(storeShop.owned);
		for (const item of catalogue.items) if (item.starter === true) ids.add(item.id);
		return ids;
	});

	const slotItems = $derived(
		catalogue.items.filter((item) => item.slot === activeTab && ownedIds.has(item.id))
	);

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

	const regionLabels = $derived(
		Array.from({ length: Math.max(1, activeItem?.regions ?? 1) }, (_, index) => index + 1).map(
			(region) => wardrobeText(`wardrobe_region_${region}`, `Region ${region}`, locale)
		)
	);

	const skinHex = $derived(swatches.find((swatch) => swatch.id === draft.skin)?.hex ?? "#000000");

	const tabs = $derived(
		TAB_DEFS.map((tab) => ({ id: tab.id, label: wardrobeText(tab.key, tab.fallback, locale) }))
	);
	const activeLabel = $derived(tabs.find((tab) => tab.id === activeTab)?.label ?? activeTab);

	const tabsLabel = $derived(wardrobeText("wardrobe_tabs_label", "Wardrobe categories", locale));
	const noneLabel = $derived(wardrobeText("wardrobe_none", "None", locale));
	const blockNote = $derived(wardrobeText("wardrobe_blocked_by_set", "Blocked by set", locale));
	const saveLabel = $derived(wardrobeText("wardrobe_save", "SAVE", locale));
	const discardLabel = $derived(
		wardrobeText("wardrobe_discard_changes", "Discard Changes", locale)
	);
	const guestLabel = $derived(
		wardrobeText("wardrobe_register_to_customise", "Register to customise", locale)
	);
	const skinLabel = $derived(wardrobeText("wardrobe_skin", "Skin", locale));
	const coloursLabel = $derived(wardrobeText("wardrobe_colours", "Colours", locale));
	const lockedLabel = $derived(
		wardrobeText("wardrobe_swatch_locked", "Buy this color in the Shop", locale)
	);
	const palettesLabel = $derived(wardrobeText("wardrobe_palettes", "Palettes", locale));
	const leaveTitle = $derived(
		wardrobeText("wardrobe_leave_title", "Leave without saving?", locale)
	);
	const leaveMessage = $derived(
		wardrobeText("wardrobe_leave_message", "Your unsaved changes will be lost.", locale)
	);
	const leaveConfirm = $derived(wardrobeText("wardrobe_leave_confirm", "Leave", locale));
	const leaveCancel = $derived(wardrobeText("wardrobe_leave_cancel", "Keep editing", locale));

	const saveFailure = $derived.by(() => {
		if (saveError === null) return null;
		const entry = SAVE_FAILURE_TEXT[saveError];
		return entry
			? wardrobeText(entry[0], entry[1], locale)
			: wardrobeText("error_generic", "Something went wrong.", locale);
	});

	/** The item worn in a slot, or null for an empty or shape-less slot. */
	function equippedIn(loadout: Loadout, slot: AvatarSlot): string | null {
		if (slot === "shape") return loadout.shape;
		return loadout.slots[slot]?.item ?? null;
	}

	const equippedHere = $derived(equippedIn(draft, activeTab));
	const activeChoice = $derived(activeTab === "shape" ? undefined : draft.slots[activeTab]);
	const activeItem = $derived(
		activeTab === "shape"
			? catalogue.items.find((item) => item.id === draft.shape)
			: catalogue.items.find((item) => item.id === activeChoice?.item)
	);

	function selectTab(id: string): void {
		activeTab = id as AvatarSlot;
	}

	function equipCard(item: CatalogueItem): void {
		userEdited = true;
		draft = equip(draft, catalogue, item);
	}

	function clearSlot(): void {
		if (activeTab === "shape") return;
		userEdited = true;
		draft = unequip(draft, activeTab);
	}

	function pickColour(slot: AvatarSlot, region: number, swatchId: string): void {
		userEdited = true;
		draft = setColour(draft, slot, region, swatchId);
	}

	async function save(): Promise<void> {
		// INFO: a successful save updates storeAvatar.loadout, which re-derives
		// the baseline and clears the unsaved marker.
		const result = await storeAvatar.save(cloneLoadout(draft));
		if (result.ok) {
			saveError = null;
			userEdited = false;
			return;
		}
		saveError = result.code;
		// INFO: the server checks ownership on save; a rejection naming an item
		// the account no longer owns is stale state, so refresh the owned list.
		if (namesUnowned(result.code)) await storeShop.fetchMine?.();
	}

	function revert(): void {
		userEdited = false;
		draft = cloneLoadout(saved);
	}

	/** INFO: a match start never waits on the prompt; the draft is dropped. */
	function guardLeave(to: AppScreen): boolean {
		if (leaving || to === "game" || !dirty) return true;
		pendingScreen = to;
		confirmOpen = true;
		return false;
	}

	function confirmLeave(): void {
		confirmOpen = false;
		leaving = true;
		if (pendingScreen) storeNavigation.goto(pendingScreen);
		pendingScreen = null;
	}

	function cancelLeave(): void {
		confirmOpen = false;
		pendingScreen = null;
	}

	onMount(() => {
		if (initialSlot === null) {
			const requested = storeNavigation.consumeWardrobeSlot?.();
			if (requested) activeTab = requested;
		}
		if (!guest) {
			// INFO: the deep-link fallback; the App's hydration is the primary path.
			if (storeAvatar.loadout === null && storeAvatar.status === "idle") {
				void storeAvatar.fetchMine();
			}
			void storeShop.fetchMine?.();
		}
		storeNavigation.setLeaveGuard(guardLeave);
		return () => storeNavigation.setLeaveGuard(null);
	});
</script>

<div class="wardrobe-screen" style:background-color={HOME_BACKGROUND_HINT_CSS}>
	<ShopBackdrop dim={0.45} />

	<header class="wardrobe-header">
		{#if !guest}
			{#if dirty}
				<button type="button" class="btn-secondary" onclick={revert}>{discardLabel}</button>
			{/if}
			<button type="button" class="btn" onclick={save}>{saveLabel}</button>
		{/if}
	</header>

	{#if !guest && saveFailure}
		<p class="wardrobe-error font-tiny" role="alert">{saveFailure}</p>
	{/if}

	{#if guest}
		<p class="wardrobe-guest font-tiny">{guestLabel}</p>
	{:else}
		<div class="wardrobe-body">
			<div class="wardrobe-left">
				<div class="wardrobe-stage" data-equipped={equippedHere}>
					<AvatarStage loadout={draft} />
				</div>

				<ColourRow
					regions={1}
					colours={[draft.skin]}
					palettes={catalogue.palettes}
					locked={lockedSwatches}
					{lockedLabel}
					paletteLabel={palettesLabel}
					{noneLabel}
					allowReset={false}
					onlocked={() => storeNavigation.goto("shop")}
					regionLabels={[skinLabel]}
					label={skinLabel}
					onpick={(_region, swatchId) => pickColour("shape", 0, swatchId)}
				/>
			</div>

			<div class="wardrobe-right">
				<SlotTabs {tabs} active={activeTab} onselect={selectTab} label={tabsLabel} />

				{#key activeTab}
					<SlotPicker
						items={slotItems}
						equipped={equippedHere}
						blocked={slotBlocked}
						{allowNone}
						{noneLabel}
						{blockNote}
						label={activeLabel}
						loadout={draft}
						onselect={equipCard}
						onnone={clearSlot}
					/>
				{/key}

				{#if activeTab !== "shape" && activeItem && activeItem.regions > 0 && activeItem.tint !== "none"}
					<ColourRow
						regions={activeItem.regions}
						colours={activeChoice?.colours ?? []}
						palettes={catalogue.palettes}
						locked={lockedSwatches}
						{lockedLabel}
						paletteLabel={palettesLabel}
						{noneLabel}
						onlocked={() => storeNavigation.goto("shop")}
						{regionLabels}
						label={coloursLabel}
						skinFirst={activeTab === "motif"}
						{skinHex}
						{skinLabel}
						onpick={(region, swatchId) => pickColour(activeTab, region, swatchId)}
					/>
				{/if}
			</div>
		</div>
	{/if}

	<Modal bind:open={confirmOpen} ariaLabel={leaveTitle} dismissible={false}>
		<div class="wardrobe-confirm">
			<h2 class="wardrobe-confirm-title font-heading">{leaveTitle}</h2>
			<p class="wardrobe-confirm-text font-tiny">{leaveMessage}</p>
			<div class="wardrobe-confirm-actions">
				<button type="button" class="btn-secondary" onclick={cancelLeave}>
					{leaveCancel}
				</button>
				<button type="button" class="btn" onclick={confirmLeave}>
					{leaveConfirm}
				</button>
			</div>
		</div>
	</Modal>
</div>

<style>
	.wardrobe-screen {
		position: relative;
		display: flex;
		flex-direction: column;
		gap: 1rem;
		/* Fill the shell's main pane and scroll inside it, so the shader
		   backdrop and the layout never spill past the TopBar/NavBar chrome. */
		height: 100%;
		min-height: 0;
		overflow-y: auto;
		padding: 1rem;
	}

	.wardrobe-header,
	.wardrobe-body,
	.wardrobe-error,
	.wardrobe-guest {
		position: relative;
		z-index: 1;
	}

	.wardrobe-header {
		display: flex;
		align-items: center;
		justify-content: flex-end;
		gap: 1rem;
	}

	.wardrobe-body {
		display: grid;
		grid-template-columns: minmax(0, 1.2fr) minmax(0, 1fr);
		gap: 1.5rem;
		align-items: start;
	}

	.wardrobe-left {
		display: flex;
		flex-direction: column;
		gap: 0.75rem;
	}

	.wardrobe-stage {
		position: relative;
		height: min(70vh, 44rem);
		min-height: 384px;
	}

	.wardrobe-right {
		display: flex;
		flex-direction: column;
		gap: 0.75rem;
	}

	.wardrobe-guest {
		margin: 0;
		padding: 2rem 1rem;
		text-align: center;
		color: var(--text);
	}

	.wardrobe-error {
		margin: 0;
		color: var(--danger, #ff6b6b);
		text-align: center;
	}

	.wardrobe-confirm {
		display: flex;
		flex-direction: column;
		gap: 0.75rem;
		padding: 1.25rem;
		border: 2px solid var(--border);
		background: var(--surface);
	}

	.wardrobe-confirm-title {
		margin: 0;
		color: var(--text-h);
	}

	.wardrobe-confirm-text {
		margin: 0;
		color: var(--text);
	}

	.wardrobe-confirm-actions {
		display: flex;
		justify-content: flex-end;
		gap: 0.5rem;
	}

	@media (max-width: 900px) {
		.wardrobe-body {
			grid-template-columns: minmax(0, 1fr);
		}
	}
</style>
