<!-- A deck's visibility as one of the three server values. -->
<script lang="ts">
	import { storeI18n } from "$stores/i18n.svelte";
	import * as m from "$lib/paraglide/messages.js";
	import type { DeckVisibility } from "$stores/decksStore.svelte";

	let { visibility }: { visibility: DeckVisibility } = $props();

	const locale = $derived(storeI18n.locale);
	const label = $derived(
		visibility === "public"
			? m.decks_visibility_public({}, { locale })
			: visibility === "friends"
				? m.decks_visibility_friends({}, { locale })
				: m.decks_visibility_private({}, { locale })
	);
</script>

<span class="deck-visibility pixel-bordered" data-visibility={visibility}>{label}</span>

<style>
	.deck-visibility {
		display: inline-flex;
		align-items: center;
		padding: 1px calc(var(--space-2) + 2px);
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 0.62rem;
		line-height: 1.3;
		letter-spacing: 0.06em;
		text-transform: uppercase;
		--pc-fill: var(--surface-deep);
		--pc-border: var(--border);
		color: var(--text);
	}

	.deck-visibility[data-visibility="friends"] {
		--pc-border: var(--blueCard);
		color: var(--blueCard);
	}

	.deck-visibility[data-visibility="public"] {
		--pc-border: var(--accent);
		color: var(--accent);
	}
</style>
