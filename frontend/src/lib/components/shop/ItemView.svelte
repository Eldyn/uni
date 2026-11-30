<!-- The shop item view: the preview stage with its mode toggle, the info
     column (type plate, NEW flag, name, rarity, a rule set's mods) and the
     action bar (wishlist toggle, then buy / use / owned). Wide or landscape
     containers put the stage left and the info right; narrow ones stack them
     and keep the action bar stuck to the bottom. A rule set has no art, so a
     rules plate takes the stage slot. -->
<script lang="ts">
	import { serverNow } from "$lib/content/serverClock";
	import { onMount } from "svelte";
	import BlankIcon from "$components/common/BlankIcon.svelte";
	import ItemStage from "$components/shop/ItemStage.svelte";
	import { itemLabelKey, shopItemText } from "$components/shop/ItemCard.svelte";
	import { activeSale, isNew } from "$lib/avatar/catalogue";
	import { isCosmeticSlot, type CatalogueItem, type Loadout } from "$lib/avatar/types";
	import { gamePreviewAvailable } from "$lib/gamePreview/previewAvailability";
	import {
		defaultPreviewMode,
		hasWideStage,
		offeredPreviewModes,
		type PreviewMode
	} from "$lib/shop/itemView";
	import { SHOP_TYPE_META, shopTypeOf, type ShopType } from "$lib/shop/itemTypes";
	import { rarityLabelColour, rarityLabelKey } from "$lib/shop/rarity";
	import { readableModId, type RuleSetItem } from "$lib/shop/rules";
	import { ruleIcon } from "$lib/data/lobbyCatalogs";
	import { storeI18n } from "$stores/i18n.svelte";

	type ShopEntry = CatalogueItem | RuleSetItem;

	let {
		item,
		owned,
		viewer,
		wishlisted = false,
		wishlistCount = 0,
		showWishlist = true,
		nowMs = serverNow(),
		onbuy,
		ontoggle,
		onclose
	}: {
		item: ShopEntry;
		owned: boolean;
		/** The viewer's saved look: the on-me preview wears the item on it. */
		viewer: Loadout;
		wishlisted?: boolean;
		wishlistCount?: number;
		/** False for guests: the wishlist toggle is not rendered. */
		showWishlist?: boolean;
		/** The clock for the NEW flag and the sale window. */
		nowMs?: number;
		/** Opens the purchase modal; for an owned table cosmetic it equips. */
		onbuy: () => void;
		ontoggle: () => void;
		onclose: () => void;
	} = $props();

	/** The toggle's labels; a set's poster is its only mode, so never toggled. */
	const MODE_LABELS: Record<PreviewMode, { key: string; fallback: string }> = {
		isolated: { key: "shop_view_isolated", fallback: "Isolated" },
		onme: { key: "shop_view_onme", fallback: "On me" },
		game: { key: "shop_view_game", fallback: "Game" },
		poster: { key: "shop_view_art", fallback: "Art" }
	};

	const MODE_STEP: Record<string, number> = {
		ArrowRight: 1,
		ArrowDown: 1,
		ArrowLeft: -1,
		ArrowUp: -1
	};

	function isRuleSetItem(entry: ShopEntry): entry is RuleSetItem {
		return "mods" in entry;
	}

	let heading = $state<HTMLHeadingElement | null>(null);
	let modeButtons = $state<HTMLButtonElement[]>([]);
	let chosenMode = $state<PreviewMode | null>(null);

	/** The one accessible name of the view, used by the section too. */
	const headingId = "item-view-name";

	const locale = $derived(storeI18n.locale);
	const ruleSet = $derived(isRuleSetItem(item) ? item : null);
	const catalogueItem = $derived(isRuleSetItem(item) ? null : item);

	const name = $derived(shopItemText(itemLabelKey(item.id), item.name, locale));
	const rarityName = $derived(shopItemText(rarityLabelKey(item.rarity), item.rarity, locale));
	const shopType = $derived<ShopType>(catalogueItem ? shopTypeOf(catalogueItem) : "rules");
	const typeMeta = $derived(SHOP_TYPE_META[shopType]);
	const typeLabel = $derived(shopItemText(typeMeta.labelKey, typeMeta.fallback, locale));
	const newLabel = $derived(shopItemText("shop_flag_new", "NEW", locale));
	const flaggedNew = $derived(!owned && catalogueItem !== null && isNew(catalogueItem, nowMs));

	const modes = $derived(catalogueItem ? offeredPreviewModes(catalogueItem) : []);
	const mode = $derived(
		chosenMode && modes.includes(chosenMode)
			? chosenMode
			: defaultPreviewMode(modes, gamePreviewAvailable())
	);
	const wideStage = $derived(catalogueItem !== null && hasWideStage(catalogueItem));
	const modesLabel = $derived(shopItemText("shop_view_modes", "Preview mode", locale));
	/** The art draws the name in its backdrop, so the info column hides it. */
	const backdropName = $derived(catalogueItem !== null && mode === "poster");

	const currencyName = $derived(shopItemText("shop_currency_name", "Blank", locale));
	const buyLabel = $derived(shopItemText("shop_buy", "BUY", locale));
	const ownedLabel = $derived(shopItemText("shop_owned", "OWNED", locale));
	const useLabel = $derived(shopItemText("shop_view_use", "Use", locale));
	const closeLabel = $derived(shopItemText("shop_view_close", "Back to shop", locale));
	const addLabel = $derived(shopItemText("shop_wishlist_add", "Add to wishlist", locale));
	const removeLabel = $derived(
		shopItemText("shop_wishlist_remove", "Remove from wishlist", locale)
	);

	const sale = $derived(owned || !catalogueItem ? null : activeSale(catalogueItem, nowMs));
	const currentPrice = $derived(sale?.price ?? item.price);
	const usable = $derived(owned && catalogueItem !== null && isCosmeticSlot(catalogueItem.slot));

	function modeLabel(entry: PreviewMode): string {
		const label = MODE_LABELS[entry];
		return shopItemText(label.key, label.fallback, locale);
	}

	function modName(id: string): string {
		return shopItemText(`rule_label_${id}`, readableModId(id), locale);
	}

	function moveMode(event: KeyboardEvent, index: number): void {
		let next: number;
		if (event.key === "Home") next = 0;
		else if (event.key === "End") next = modes.length - 1;
		else if (event.key in MODE_STEP) {
			next = (index + MODE_STEP[event.key] + modes.length) % modes.length;
		} else return;

		event.preventDefault();
		chosenMode = modes[next];
		modeButtons[next]?.focus();
	}

	onMount(() => {
		heading?.focus({ preventScroll: true });
	});
</script>

<section class="item-view" aria-labelledby={headingId}>
	<div class="view-scroll" class:has-toggle={modes.length > 1}>
		<div class="view-top">
			<button type="button" class="btn-ghost view-close" onclick={onclose}>
				<span class="pixelart-icons-font-chevron-left-2" aria-hidden="true"></span>
				{closeLabel}
			</button>
		</div>

		<div class="view-stage-column">
			<div
				class="view-stage"
				data-mode={catalogueItem ? mode : undefined}
				data-shape={wideStage ? "wide" : "square"}
			>
				{#if catalogueItem}
					<ItemStage
						item={catalogueItem}
						{viewer}
						{owned}
						{mode}
						wide={wideStage}
						backdropTitle={backdropName ? name : null}
					/>
				{:else}
					<div class="rule-plate" aria-hidden="true" style="--type-colour: {typeMeta.color}">
						<span class="rule-plate-glyph pixelart-icons-font-{typeMeta.glyph}"></span>
					</div>
				{/if}
			</div>

			{#if modes.length > 1}
				<div class="mode-toggle pixel-bordered" role="radiogroup" aria-label={modesLabel}>
					{#each modes as entry, index (entry)}
						<button
							type="button"
							class="mode-option"
							role="radio"
							aria-checked={entry === mode}
							tabindex={entry === mode ? 0 : -1}
							bind:this={modeButtons[index]}
							onclick={() => (chosenMode = entry)}
							onkeydown={(event) => moveMode(event, index)}
						>
							{modeLabel(entry)}
						</button>
					{/each}
				</div>
			{/if}
		</div>

		<div class="view-info">
			<div class="view-labels">
				<span
					class="type-plate pixel-bordered"
					data-type={shopType}
					style="--type-colour: {typeMeta.color}"
				>
					<span class="pixelart-icons-font-{typeMeta.glyph}" aria-hidden="true"></span>
					{typeLabel}
				</span>
				{#if flaggedNew}
					<span class="new-flag pixel-bordered">{newLabel}</span>
				{/if}
			</div>

			<h2
				id={headingId}
				class="view-name font-heading"
				class:sr-only={backdropName}
				tabindex="-1"
				bind:this={heading}
			>
				{name}
			</h2>
			<p
				class="view-rarity font-tiny"
				style:color={rarityLabelColour(item.rarity, "var(--backdrop-text)")}
			>
				{rarityName}
			</p>

			{#if ruleSet}
				<ul class="view-mods font-tiny">
					{#each ruleSet.mods as mod (mod)}
						<li>
							<span class="mod-icon {ruleIcon(mod)}" aria-hidden="true"></span>
							{modName(mod)}
						</li>
					{/each}
				</ul>
			{/if}
		</div>

		<div class="action-bar">
			{#if showWishlist}
				<button
					type="button"
					class="wishlist-toggle pixel-bordered"
					aria-pressed={wishlisted}
					aria-label={wishlisted ? removeLabel : addLabel}
					onclick={ontoggle}
				>
					<svg class="wishlist-bookmark" viewBox="0 0 10 10" aria-hidden="true">
						<path d="M2 1h6v8L5 6.5 2 9z" />
					</svg>
					<span class="wishlist-count" aria-hidden="true">{wishlistCount}</span>
				</button>
			{/if}

			{#if !owned}
				<button type="button" class="btn item-action" data-state="buy" onclick={onbuy}>
					<span class="action-label">{buyLabel}</span>
					<span class="action-price">
						{#if sale}
							<s class="price-old">{item.price}</s>
							<span class="sale-flag pixel-bordered">-{sale.percentOff}%</span>
						{/if}
						<span class="price-current"><BlankIcon label={currencyName} />{currentPrice}</span>
					</span>
				</button>
			{:else if usable}
				<button type="button" class="btn item-action" data-state="owned" onclick={onbuy}>
					<span class="action-label">{useLabel}</span>
				</button>
			{:else}
				<button type="button" class="btn item-action" data-state="owned" disabled>
					<span class="action-label">{ownedLabel}</span>
				</button>
			{/if}
		</div>
	</div>
</section>

<style>
	/* INFO: the view flexes into the shop pane instead of trusting a percent
	   height, so its own scroller (and the sticky action bar) is always bounded
	   by the pane. It is a size container: the stage is sized by the pane's
	   height (cqh), not the window's, which also counts the shell chrome. */
	.item-view {
		container-type: size;
		container-name: item-view;
		display: flex;
		flex: 1 1 0;
		flex-direction: column;
		width: 100%;
		height: 100%;
		min-width: 0;
		min-height: 0;
	}

	/* INFO: the action bar is a direct child of this scroller, so its sticky
	   range is the whole scroll content and it can always reach the bottom
	   edge; inside a column it could not rise above that column's top. */
	.view-scroll {
		display: flex;
		flex: 1 1 0;
		flex-direction: column;
		gap: 1rem;
		min-height: 0;
		padding: 0.5rem 0.75rem 0;
		overflow-x: hidden;
		overflow-y: auto;
	}

	.view-top {
		display: flex;
	}

	.view-close {
		display: inline-flex;
		align-items: center;
		gap: 0.4rem;
		min-height: 44px;
		padding: 0.5rem 0.75rem;
		color: var(--backdrop-accent);
	}

	.view-stage-column {
		display: flex;
		flex-direction: column;
		align-items: center;
		gap: 0.75rem;
		min-width: 0;
	}

	.view-stage {
		width: min(100%, 50cqh);
		aspect-ratio: 1;
	}

	/* INFO: a table cosmetic keeps one 4:3 stage in its Game and Art modes,
	   so the toggle never moves the info or the action bar. */
	.view-stage[data-shape="wide"] {
		width: min(100%, calc(50cqh * 4 / 3));
		aspect-ratio: 4 / 3;
	}

	/* INFO: a rule set has no art; its plate keeps the stage slot, so the
	   view has the same shape as for any other item. */
	.rule-plate {
		--stage-dot: color-mix(in srgb, var(--text) 16%, transparent);

		container-type: inline-size;
		display: grid;
		place-items: center;
		width: 100%;
		height: 100%;
		border: 2px solid var(--border);
		background-color: var(--surface-deep);
		background-image: radial-gradient(var(--stage-dot) 1px, transparent 1px);
		background-size: 12px 12px;
		background-position: 6px 6px;
		box-sizing: border-box;
		color: var(--type-colour);
	}

	.rule-plate-glyph {
		font-size: 40cqi;
		line-height: 1;
	}

	.mode-toggle {
		--pc-fill: var(--surface-deep);
		--pc-border: var(--border);
		display: flex;
		gap: 0.25rem;
		padding: calc(0.25rem + 2px);
	}

	.mode-option {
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
		transition: background-color 0.12s ease;
	}

	.mode-option[aria-checked="true"] {
		background: var(--accent);
		color: var(--bg);
	}

	/* INFO: the global inset accent ring vanishes on the accent-filled checked
	   option, which keeps focus under roving tabindex; two rings in text and
	   page colour stay visible on both the fill and the dark panel. */
	.mode-option:focus-visible {
		box-shadow:
			inset 0 0 0 2px var(--text-h),
			inset 0 0 0 4px var(--bg);
	}

	.mode-option:hover:not([aria-checked="true"]) {
		color: var(--accent);
	}

	.view-info {
		display: flex;
		flex-direction: column;
		align-items: flex-start;
		gap: 0.5rem;
		padding-bottom: 1rem;
	}

	.view-labels {
		display: flex;
		flex-wrap: wrap;
		gap: 0.4rem;
	}

	.view-name {
		margin: 0;
		min-width: 0;
		overflow-wrap: anywhere;
		font-size: 1.25rem;
		color: var(--backdrop-text-h);
	}

	/* INFO: the title only takes focus from script (on open, after a buy), so
	   screen readers start there; a ring would sit on it in every view. */
	.view-name:focus,
	.view-name:focus-visible {
		outline: none;
	}

	.view-rarity {
		margin: 0;
		text-transform: uppercase;
		letter-spacing: 0.08em;
	}

	.view-mods {
		display: flex;
		flex-direction: column;
		gap: 0.25rem;
		margin: 0;
		padding: 0;
		list-style: none;
		color: var(--backdrop-text);
	}

	.view-mods li {
		display: flex;
		align-items: center;
		gap: 0.4rem;
	}

	.mod-icon {
		color: var(--backdrop-accent);
	}

	.type-plate,
	.new-flag,
	.sale-flag {
		display: inline-flex;
		align-items: center;
		gap: 0.2rem;
		padding: calc(0.1rem + 2px) calc(0.3rem + 2px);
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 0.7rem;
		line-height: 1;
		letter-spacing: 0.04em;
		text-transform: uppercase;
		white-space: nowrap;
		--pc-border: var(--pixel-shadow);
	}

	.type-plate {
		--pc-fill: var(--type-colour);
		color: var(--blackCard);
	}

	.type-plate[data-type="cards"],
	.type-plate[data-type="rules"] {
		color: var(--on-card-fill);
	}

	.new-flag {
		--pc-fill: var(--greenCard);
		color: var(--blackCard);
	}

	.sale-flag {
		--pc-fill: var(--redCard);
		color: var(--on-card-fill);
	}

	/* INFO: the chat launcher (ChatDock.svelte: w-12, right-4 plus the right
	   safe area) floats over the bottom-right corner on every layout, so the
	   bar keeps that footprint free and the price is never covered. The bar
	   has no fill, so only its opaque buttons take clicks. */
	.action-bar {
		--chat-launcher-reserve: calc(3rem + 1rem + env(safe-area-inset-right, 0px));

		position: sticky;
		bottom: 0;
		z-index: 2;
		display: flex;
		align-items: stretch;
		gap: 0.5rem;
		margin-top: auto;
		padding: 0.75rem 0 calc(0.75rem + env(safe-area-inset-bottom, 0px));
		padding-inline-end: var(--chat-launcher-reserve);
		pointer-events: none;
	}

	.action-bar > * {
		pointer-events: auto;
	}

	.wishlist-toggle {
		display: inline-flex;
		align-items: center;
		justify-content: center;
		gap: 0.3rem;
		min-width: 44px;
		min-height: 44px;
		padding: 0 0.75rem;
		border: none;
		background: transparent;
		color: var(--text);
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 0.8rem;
		cursor: pointer;
		--pc-border: var(--border);
		--pc-fill: var(--surface);
	}

	.wishlist-toggle[aria-pressed="true"] {
		color: var(--accent);
		--pc-border: var(--accent);
	}

	.wishlist-toggle:hover,
	.wishlist-toggle:focus-visible {
		color: var(--accent);
	}

	.wishlist-bookmark {
		width: 0.9rem;
		height: 0.9rem;
		fill: currentColor;
	}

	.item-action {
		display: flex;
		flex: 1;
		align-items: center;
		justify-content: space-between;
		gap: 0.75rem;
		min-height: 44px;
		padding: 0.5rem 1rem;
	}

	.item-action[data-state="owned"] {
		justify-content: center;
	}

	/* INFO: the global half-opacity would let the shader show through the
	   button; this opaque mix is the fill it had on the old bar. */
	.item-action:disabled {
		opacity: 1;
		background: color-mix(in srgb, var(--accent) 50%, var(--bg));
	}

	.action-label {
		text-transform: uppercase;
		letter-spacing: 0.06em;
	}

	.action-price {
		display: flex;
		align-items: center;
		gap: 0.4rem;
		font-family: var(--pypx);
		font-weight: 800;
	}

	.price-old {
		opacity: 0.8;
		text-decoration: line-through;
		text-decoration-thickness: 2px;
	}

	.price-current {
		display: flex;
		align-items: center;
		gap: 0.3rem;
	}

	/* INFO: wide or landscape views put the stage left, as large as the view
	   allows while the right column keeps --info-min, and the close button,
	   the info, the mode toggle and the action bar right. Only the info
	   scrolls, so the action bar stays in view. */
	@container item-view (min-width: 640px) or ((orientation: landscape) and (min-width: 400px)) {
		.view-scroll {
			--info-min: 15rem;
			--stage-height: calc(100cqh - 1.25rem);
			--stage-cap: calc(100cqw - 3rem - var(--info-min));

			display: grid;
			grid-template-columns: auto minmax(0, 1fr);
			grid-template-rows: auto minmax(0, auto) auto minmax(0, 1fr) auto;
			grid-template-areas:
				"stage top"
				"stage info"
				"stage toggle"
				"stage ."
				"stage bar";
			gap: 0.5rem 1.5rem;
			overflow: hidden;
		}

		.view-top {
			grid-area: top;
		}

		.view-stage-column {
			display: contents;
		}

		.view-stage {
			grid-area: stage;
			align-self: start;
			width: min(var(--stage-height), 50cqw, var(--stage-cap));
		}

		.view-stage[data-shape="wide"] {
			width: min(calc(var(--stage-height) * 4 / 3), var(--stage-cap));
		}

		.mode-toggle {
			grid-area: toggle;
			flex-wrap: wrap;
			justify-self: start;
		}

		.view-info {
			grid-area: info;
			min-height: 0;
			padding-bottom: 0;
			overflow-y: auto;
		}

		.action-bar {
			grid-area: bar;
		}
	}

	/* INFO: a short landscape view (a phone on its side) gives the stage the
	   whole height above the action bar, which spans both columns, so the
	   stage is not squeezed by the bar and the toggle. */
	@container item-view (orientation: landscape) and (min-width: 400px) and (max-height: 479px) {
		.view-scroll {
			--info-min: 10rem;
			--stage-height: calc(100cqh - 5.5rem);

			grid-template-areas:
				"stage top"
				"stage info"
				"stage toggle"
				"stage ."
				"bar bar";
		}

		.view-close {
			padding-inline: 0.25rem;
		}

		.mode-option {
			padding-inline: 0.6rem;
		}
	}

	@media (prefers-reduced-motion: reduce) {
		.mode-option {
			transition: none;
		}
	}
</style>
