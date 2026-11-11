<!-- One item on the shop stage: art on a square stage tile, then the bottom
     strip with the item name centred above the price or an OWNED ribbon, all
     inside a rarity frame. A click or Enter asks the screen to open the
     purchase modal. -->
<script module lang="ts">
	import * as messages from "$lib/paraglide/messages.js";
	import type { CatalogueItem } from "$lib/avatar/types";

	/** The paraglide key that names a catalogue item: `uni:eyes_dot` -> `shop_item_uni_eyes_dot`. */
	export function itemLabelKey(id: string): string {
		return `shop_item_${id.replaceAll(":", "_")}`;
	}

	/**
	 * Resolve a shop message key, falling back to the English default when the
	 * key does not exist, such as a catalogue item without a translated name.
	 */
	export function shopItemText(
		key: string,
		fallback: string,
		locale: string,
		inputs: Record<string, string | number> = {}
	): string {
		const translate = (messages as Record<string, unknown>)[key];
		if (typeof translate !== "function") return fallback;
		const value = (translate as (inputs: object, options: { locale: string }) => unknown)(inputs, {
			locale
		});
		return typeof value === "string" && value.length > 0 ? value : fallback;
	}
</script>

<script lang="ts">
	import { serverNow } from "$lib/content/serverClock";
	import AvatarFit from "$components/common/AvatarFit.svelte";
	import PriceTag from "$components/shop/PriceTag.svelte";
	import RarityFrame from "$components/shop/RarityFrame.svelte";
	import { activeSale } from "$lib/avatar/catalogue";
	import { itemPreviewLoadout } from "$lib/avatar/previewLoadout";
	import type { Loadout } from "$lib/avatar/types";
	import { storeI18n } from "$stores/i18n.svelte";

	let {
		item,
		owned,
		selected,
		loadout,
		onselect,
		nowMs = serverNow()
	}: {
		item: CatalogueItem;
		owned: boolean;
		selected: boolean;
		/** The viewer's saved look: its shape and skin dress the preview. */
		loadout: Loadout;
		onselect: () => void;
		nowMs?: number;
	} = $props();

	const locale = $derived(storeI18n.locale);
	const currencyName = $derived(shopItemText("shop_currency_name", "Blank", locale));
	const name = $derived(shopItemText(itemLabelKey(item.id), item.id, locale));
	const ownedLabel = $derived(shopItemText("shop_owned", "OWNED", locale));
	const preview = $derived(itemPreviewLoadout(item, loadout, owned));
	const sale = $derived(owned ? null : activeSale(item, nowMs));
	const priceSummary = $derived(
		owned
			? ownedLabel
			: [`${sale?.price ?? item.price} ${currencyName}`, sale ? `-${sale.percentOff}%` : ""]
					.filter(Boolean)
					.join(" ")
	);

	function activate(event: KeyboardEvent): void {
		if (event.key !== "Enter") return;
		// Stop the browser's own Enter-to-click so onselect fires exactly once.
		event.preventDefault();
		onselect();
	}
</script>

<button
	type="button"
	class="item-card"
	data-item-id={item.id}
	data-selected={selected ? "true" : "false"}
	aria-label="{name}, {priceSummary}"
	tabindex={selected ? 0 : -1}
	onclick={onselect}
	onkeydown={activate}
>
	<RarityFrame rarity={item.rarity}>
		<span class="item-art-tile pixel-bordered">
			<span class="item-art" aria-hidden="true"><AvatarFit loadout={preview} /></span>
		</span>
		<span class="item-footer">
			<span class="item-name font-tiny">{name}</span>
			<span class="item-meta">
				{#if owned}
					<span class="item-owned font-tiny">{ownedLabel}</span>
				{:else}
					<span class="item-price font-pixel">
						<PriceTag {item} {nowMs} />
					</span>
				{/if}
			</span>
		</span>
	</RarityFrame>
</button>

<style>
	.item-card {
		display: block;
		width: 100%;
		padding: 0;
		border: none;
		background: none;
		color: var(--text);
		cursor: pointer;
		/* A card is a square tile, so it opts out of the global notch clip. */
		clip-path: none;
	}

	/* A rarity-tinted diagonal stripe behind the whole card, so a card of any
	   rarity reads at a glance while the name and price stay on a surface they
	   remain legible on. */
	.item-card :global(.rarity-frame) {
		aspect-ratio: 1;
		background: repeating-linear-gradient(
			135deg,
			color-mix(in srgb, var(--rarity-colour) 22%, var(--surface-deep)) 0 9px,
			color-mix(in srgb, var(--rarity-colour) 8%, var(--surface-deep)) 9px 18px
		);
		transition:
			transform 0.12s ease,
			box-shadow 0.12s ease,
			filter 0.12s ease;
	}

	.item-card:hover :global(.rarity-frame),
	.item-card:focus-visible :global(.rarity-frame) {
		filter: brightness(1.12);
		transform: translateY(-2px);
		box-shadow: 0 0 14px color-mix(in srgb, var(--rarity-colour) 65%, transparent);
	}

	.item-art-tile {
		display: grid;
		grid-template-columns: minmax(0, 1fr);
		place-items: center;
		width: 100%;
		aspect-ratio: 1;
		overflow: hidden;
		border-radius: 0;
		--pc-fill: var(--surface);
	}

	.item-art {
		display: block;
		width: 100%;
		height: 100%;
	}

	.item-footer {
		position: absolute;
		right: 0;
		bottom: 0;
		left: 0;
		z-index: 2;
		display: flex;
		flex-direction: column;
		padding: 0.3rem 0.4rem 0.35rem;
		background: color-mix(in srgb, var(--surface-deep) 86%, transparent);
	}

	.item-meta {
		display: flex;
		align-items: center;
	}

	.item-name {
		/* A very long or pseudo-localised name wraps instead of widening the card. */
		min-width: 0;
		padding: 0 0 0.1rem;
		overflow-wrap: anywhere;
		text-align: center;
		line-height: 1.15;
		color: var(--text-h);
	}

	.item-price,
	.item-owned {
		display: flex;
		align-items: center;
		gap: 0.3rem;
		font-size: 0.85rem;
	}

	.item-price {
		display: inline-flex;
		align-items: center;
		gap: 0.3rem;
		color: var(--accent);
	}

	.item-owned {
		color: var(--accent);
		letter-spacing: 0.06em;
	}
</style>
