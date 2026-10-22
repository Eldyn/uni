<!-- One square customisation tile: the item art on its rarity-tinted square and
     the accent outline when selected. An item the account does not own shows
     only the Blanks icon in the bottom-left corner; the tile carries no text. -->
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
	import { RARITY_COLOURS, rarityTileBackground } from "$lib/shop/rarity";
	import type { CatalogueItem, Loadout } from "$lib/avatar/types";
	import { storeI18n } from "$stores/i18n.svelte";

	let {
		item,
		owned,
		selected = false,
		loadout,
		onselect
	}: {
		item: CatalogueItem;
		owned: boolean;
		selected?: boolean;
		/** The viewer's saved look: its shape and skin dress the preview. */
		loadout: Loadout;
		onselect: () => void;
	} = $props();

	const locale = $derived(storeI18n.locale);
	const currencyName = $derived(shopItemText("shop_currency_name", "Blank", locale));
	const name = $derived(shopItemText(itemLabelKey(item.id), item.name, locale));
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
	style="--rarity-colour: {RARITY_COLOURS[item.rarity]}; --tile-bg: {tileBackground}"
>
	<button
		type="button"
		class="item-tile-open"
		tabindex={selected ? 0 : -1}
		aria-pressed={selected}
		aria-label={name}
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
		{#if !owned}
			<span class="item-tile-blanks"><BlankIcon label={currencyName} /></span>
		{/if}
	</button>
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
		position: relative;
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

	.item-tile-blanks {
		position: absolute;
		left: 0.35rem;
		bottom: 0.35rem;
		display: flex;
		font-size: 0.85rem;
		pointer-events: none;
	}

	.item-tile:hover .item-tile-art,
	.item-tile:focus-within .item-tile-art {
		filter: brightness(1.08);
	}
</style>
