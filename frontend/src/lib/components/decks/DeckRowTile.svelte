<!-- One deck in the browse list: name, description, owner, base deck, mod
     count and the availability badge. The row opens the detail screen. -->
<script lang="ts">
	import { storeI18n } from "$stores/i18n.svelte";
	import * as m from "$lib/paraglide/messages.js";
	import DeckAvailabilityBadge from "$components/decks/DeckAvailabilityBadge.svelte";
	import DeckVisibilityBadge from "$components/decks/DeckVisibilityBadge.svelte";
	import type { DeckRow } from "$stores/decksStore.svelte";

	let { deck, onopen }: { deck: DeckRow; onopen: (deckId: number) => void } = $props();

	const locale = $derived(storeI18n.locale);
</script>

<button type="button" class="deck-row pixel-bordered" onclick={() => onopen(deck.deck_id)}>
	<span class="deck-row-head">
		<span class="deck-row-name">{deck.name}</span>
		<span class="deck-row-badges">
			{#if deck.owned}
				<span class="deck-own pixel-bordered">{m.decks_badge_mine({}, { locale })}</span>
			{/if}
			{#if deck.shared}
				<span class="deck-shared pixel-bordered">{m.decks_badge_shared({}, { locale })}</span>
			{/if}
			<DeckVisibilityBadge visibility={deck.visibility} />
			<DeckAvailabilityBadge availability={deck.availability} size="small" />
		</span>
	</span>

	{#if deck.description.trim() !== ""}
		<span class="deck-row-description">{deck.description}</span>
	{/if}

	<span class="deck-row-meta">
		<span>{m.decks_row_owner({ owner: deck.owner }, { locale })}</span>
		<span>{m.decks_row_base({ base: deck.base_deck }, { locale })}</span>
		<span>{m.decks_row_mods({ count: deck.mods.length }, { locale })}</span>
	</span>
</button>

<style>
	.deck-row {
		display: flex;
		flex-direction: column;
		gap: 0.35rem;
		width: 100%;
		padding: var(--space-3);
		text-align: left;
		color: var(--text);
		cursor: pointer;
		--pc-fill: var(--surface-deep);
		--pc-border: var(--border);
	}

	.deck-row:hover,
	.deck-row:focus-visible {
		--pc-border: var(--accent);
	}

	.deck-row-head {
		display: flex;
		flex-wrap: wrap;
		align-items: center;
		justify-content: space-between;
		gap: var(--space-2);
	}

	.deck-row-name {
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 1rem;
		letter-spacing: 0.04em;
		overflow-wrap: anywhere;
		color: var(--text-h);
	}

	.deck-row-badges {
		display: flex;
		flex-wrap: wrap;
		align-items: center;
		gap: var(--space-2);
	}

	.deck-own,
	.deck-shared {
		padding: 1px calc(var(--space-2) + 2px);
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 0.62rem;
		line-height: 1.3;
		letter-spacing: 0.06em;
		text-transform: uppercase;
		--pc-fill: var(--surface-deep);
	}

	.deck-own {
		--pc-border: var(--gold);
		color: var(--gold);
	}

	.deck-shared {
		--pc-border: var(--gold);
		color: var(--gold);
	}

	.deck-row-description {
		font-family: var(--tiny);
		font-size: var(--text-small);
		color: var(--text);
		overflow-wrap: anywhere;
	}

	.deck-row-meta {
		display: flex;
		flex-wrap: wrap;
		gap: 0.25rem 0.85rem;
		font-family: var(--tiny);
		font-size: var(--text-small);
		color: var(--text);
	}
</style>
