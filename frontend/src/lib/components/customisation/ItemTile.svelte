<!-- One square customisation tile: the item art centred on a rarity-tinted
     square, the name under it and the price or OWNED badge. An owned item can
     carry an inline action (Equip / Equipped) instead of the badge. A selected
     tile takes the accent outline; an unowned tile reads as locked. -->
<script module lang="ts">
	import { assetUrl } from "$lib/utils/assetUrl";
	import type { CatalogueItem } from "$lib/avatar/types";

	/** The art URL of a table cosmetic, or null for an avatar item. */
	export function cosmeticArtUrl(item: CatalogueItem): string | null {
		switch (item.slot) {
			case "card_face":
				return assetUrl(`/assets/${item.asset.path}/7.png`);
			case "card_back":
			case "playmat":
				return assetUrl(`/assets/${item.asset.path}`);
			default:
				return null;
		}
	}
</script>

<script lang="ts">
	import AvatarFit from "$components/common/AvatarFit.svelte";
	import BlankIcon from "$components/common/BlankIcon.svelte";
	import { itemLabelKey, shopItemText } from "$components/shop/ItemCard.svelte";
	import { itemPreviewLoadout } from "$lib/avatar/previewLoadout";
	import { RARITY_COLOURS } from "$lib/shop/rarity";
	import type { CatalogueItem, Loadout } from "$lib/avatar/types";
	import { storeI18n } from "$stores/i18n.svelte";
	import { rarityTileBackground } from "$lib/shop/rarity";

	let {
		item,
		owned,
		selected = false,
		loadout,
		actionLabel = null,
		actionDisabled = false,
		onselect,
		onaction = null
	}: {
		item: CatalogueItem;
		owned: boolean;
		selected?: boolean;
		/** The viewer's saved look: its shape and skin dress the preview. */
		loadout: Loadout;
		/** The inline action shown in place of the OWNED badge. */
		actionLabel?: string | null;
		actionDisabled?: boolean;
		onselect: () => void;
		onaction?: (() => void) | null;
	} = $props();

	const locale = $derived(storeI18n.locale);
	const currencyName = $derived(shopItemText("shop_currency_name", "Blank", locale));
	const name = $derived(shopItemText(itemLabelKey(item.id), item.name, locale));
	const ownedLabel = $derived(shopItemText("shop_owned", "OWNED", locale));
	const preview = $derived(itemPreviewLoadout(item, loadout, owned));
	const tileBackground = $derived(rarityTileBackground(item.rarity));
	const cosmeticArt = $derived(cosmeticArtUrl(item));

	function activate(event: KeyboardEvent): void {
		if (event.key !== "Enter") return;
		// Stop the browser's own Enter-to-click so onselect fires exactly once.
		event.preventDefault();
		onselect();
	}
</script>

<article
	class="item-tile"
	data-item-id={item.id}
	data-slot={item.slot}
	data-rarity={item.rarity}
	data-state={owned ? "owned" : "locked"}
	data-selected={selected ? "true" : "false"}
	data-action={owned && actionLabel !== null && onaction !== null ? "true" : "false"}
	style="--rarity-colour: {RARITY_COLOURS[item.rarity]}; --tile-bg: {tileBackground}"
>
	<button
		type="button"
		class="item-tile-open"
		tabindex={selected ? 0 : -1}
		aria-pressed={selected}
		onclick={onselect}
		onkeydown={activate}
	>
		<span class="item-tile-art">
			{#if cosmeticArt}
				<img class="item-tile-image" src={cosmeticArt} alt="" />
			{:else}
				<span class="item-tile-avatar" aria-hidden="true"><AvatarFit loadout={preview} /></span>
			{/if}
		</span>
		<span class="item-tile-caption">
			<span class="item-tile-name font-tiny">{name}</span>
			{#if !(owned && actionLabel !== null)}
				<span class="item-tile-meta">
					{#if owned}
						<span class="item-tile-owned font-tiny">{ownedLabel}</span>
					{:else}
						<span class="item-tile-price font-pixel">
							<BlankIcon label={currencyName} />{item.price}
						</span>
					{/if}
				</span>
			{/if}
		</span>
	</button>

	{#if owned && actionLabel !== null && onaction}
		<button
			type="button"
			class="item-tile-action font-tiny"
			disabled={actionDisabled}
			onclick={onaction}
		>
			{actionLabel}
		</button>
	{/if}
</article>

<style>
	.item-tile {
		position: relative;
		display: block;
		min-width: 0;
		padding: 0;
		border: 2px solid var(--rarity-colour);
		background: var(--tile-bg);
		color: var(--text);
	}

	.item-tile[data-selected="true"] {
		outline: 3px solid var(--accent);
		outline-offset: 2px;
	}

	.item-tile-open {
		display: block;
		width: 100%;
		padding: 0;
		border: none;
		background: none;
		color: inherit;
		cursor: pointer;
		clip-path: none;
	}

	.item-tile-art {
		display: grid;
		grid-template-columns: minmax(0, 1fr);
		place-items: center;
		width: 100%;
		aspect-ratio: 1;
		overflow: hidden;
		background: var(--tile-bg);
	}

	.item-tile-avatar,
	.item-tile-image {
		display: block;
		width: 100%;
		height: 100%;
	}

	.item-tile-image {
		object-fit: contain;
		image-rendering: pixelated;
	}

	.item-tile[data-state="locked"] .item-tile-art {
		filter: grayscale(0.35) brightness(0.75);
	}

	.item-tile-caption {
		display: flex;
		flex-direction: column;
		align-items: center;
		gap: 0.1rem;
		padding: 0.3rem 0.35rem 0.35rem;
		background: color-mix(in srgb, var(--surface-deep) 78%, transparent);
	}

	.item-tile[data-action="true"] .item-tile-caption {
		padding-bottom: 1.7rem;
	}

	.item-tile-name {
		min-width: 0;
		overflow-wrap: anywhere;
		text-align: center;
		line-height: 1.15;
		color: var(--text-h);
	}

	.item-tile-meta {
		display: flex;
		align-items: center;
		min-height: 1rem;
	}

	.item-tile-price,
	.item-tile-owned {
		display: flex;
		align-items: center;
		gap: 0.3rem;
		font-size: 0.8rem;
		color: var(--accent);
	}

	.item-tile-owned {
		letter-spacing: 0.06em;
	}

	.item-tile-action {
		position: absolute;
		right: 0.3rem;
		bottom: 0.3rem;
		left: 0.3rem;
		padding: 0.15rem 0.25rem;
		border: 1px solid var(--accent);
		background: color-mix(in srgb, var(--surface-deep) 70%, transparent);
		color: var(--accent);
		letter-spacing: 0.06em;
		cursor: pointer;
	}

	.item-tile-action:disabled {
		border-color: var(--border);
		color: var(--text);
		cursor: default;
	}

	.item-tile:hover .item-tile-art,
	.item-tile:focus-within .item-tile-art {
		filter: brightness(1.08);
	}
</style>
