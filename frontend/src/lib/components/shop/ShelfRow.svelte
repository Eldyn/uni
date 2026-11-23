<!-- One shop home shelf: the row title and a See all button over a sideways
     scroll-snap list of items, each drawn by the caller's snippet. No arrows:
     touch, wheel and keyboard focus move the list. An empty row draws
     nothing. -->
<script lang="ts" generics="T extends { id: string }">
	import type { Snippet } from "svelte";
	import { shopItemText } from "$components/shop/ItemCard.svelte";
	import type { ShelfRowTitle } from "$lib/shop/shopRows";
	import { storeI18n } from "$stores/i18n.svelte";

	let {
		spec,
		render,
		onseeall
	}: {
		/** The row: its id, its title and the entries it shelves. */
		spec: { id: string; title: ShelfRowTitle; items: T[] };
		render: Snippet<[T]>;
		onseeall: () => void;
	} = $props();

	const locale = $derived(storeI18n.locale);
	const title = $derived(
		spec.title.kind === "message"
			? shopItemText(spec.title.key, spec.title.fallback, locale)
			: spec.title.text
	);
	const seeAllLabel = $derived(shopItemText("shop_see_all", "See all", locale));
	const headingId = $derived(`shelf-row-title-${spec.id}`);
</script>

{#if spec.items.length > 0}
	<section class="shelf-row" data-row-id={spec.id} aria-labelledby={headingId}>
		<header class="shelf-header">
			<h2 class="shelf-title" id={headingId}>{title}</h2>
			<button
				type="button"
				class="shelf-see-all pixel-bordered"
				aria-describedby={headingId}
				onclick={onseeall}
			>
				<span>{seeAllLabel}</span>
				<span class="pixelart-icons-font-chevron-right" aria-hidden="true"></span>
			</button>
		</header>
		<div class="shelf-track" role="list">
			{#each spec.items as item (item.id)}
				<div class="shelf-slot" role="listitem">
					{@render render(item)}
				</div>
			{/each}
		</div>
	</section>
{/if}

<style>
	.shelf-row {
		container-type: inline-size;
		container-name: shelf-row;
		display: flex;
		flex-direction: column;
		gap: 0.5rem;
		min-width: 0;
	}

	.shelf-header {
		display: flex;
		align-items: center;
		justify-content: space-between;
		gap: 0.75rem;
		min-width: 0;
	}

	.shelf-title {
		margin: 0;
		min-width: 0;
		overflow: hidden;
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 1.1rem;
		letter-spacing: 0.08em;
		text-overflow: ellipsis;
		text-transform: uppercase;
		white-space: nowrap;
		color: var(--backdrop-text-h);
	}

	.shelf-see-all {
		display: inline-flex;
		flex: 0 0 auto;
		align-items: center;
		gap: 0.3rem;
		min-width: 44px;
		min-height: 44px;
		padding: 0 0.75rem;
		--pc-border: var(--accent);
		--pc-fill: var(--surface-deep);
		color: var(--accent);
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 0.8rem;
		letter-spacing: 0.06em;
		text-transform: uppercase;
		white-space: nowrap;
		cursor: pointer;
	}

	.shelf-see-all:hover {
		--pc-fill: color-mix(in srgb, var(--accent) 18%, var(--surface-deep));
		color: var(--accent-h);
	}

	/* INFO: the notch clip hides an outside outline, so draw it inside. */
	.shelf-see-all:focus-visible {
		outline: 2px solid var(--accent);
		outline-offset: -6px;
	}

	.shelf-track {
		display: grid;
		grid-auto-flow: column;
		grid-auto-columns: 9.5rem;
		gap: 0.75rem;
		padding: 0.25rem 0.125rem 0.5rem;
		overflow-x: auto;
		overscroll-behavior-x: contain;
		scroll-snap-type: x mandatory;
		scroll-padding-inline: 0.125rem;
		scrollbar-width: thin;
		scrollbar-color: var(--accent) transparent;
	}

	.shelf-slot {
		display: flex;
		min-width: 0;
		scroll-snap-align: start;
	}

	.shelf-slot > :global(*) {
		flex: 1;
	}

	@container shelf-row (min-width: 480px) {
		.shelf-track {
			grid-auto-columns: 11rem;
		}
	}

	@container shelf-row (min-width: 720px) {
		.shelf-track {
			grid-auto-columns: 12rem;
		}
	}
</style>
