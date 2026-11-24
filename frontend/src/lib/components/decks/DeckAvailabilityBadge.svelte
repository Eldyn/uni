<!-- Whether this account can play and copy a deck. The server decides; the
     badge only reports its `availability` answer. -->
<script lang="ts">
	import { storeI18n } from "$stores/i18n.svelte";
	import * as m from "$lib/paraglide/messages.js";
	import type { DeckAvailability } from "$stores/decksStore.svelte";

	let {
		availability,
		size = "normal"
	}: {
		availability: DeckAvailability;
		size?: "small" | "normal";
	} = $props();

	const locale = $derived(storeI18n.locale);
	const count = $derived(availability.missing_mods.length);
</script>

<span
	class="deck-availability pixel-bordered"
	class:deck-availability-small={size === "small"}
	data-ok={availability.ok}
	title={availability.ok ? undefined : availability.missing_mods.join(", ")}
>
	{availability.ok
		? m.decks_availability_ok({}, { locale })
		: m.decks_availability_missing({ count }, { locale })}
</span>

<style>
	.deck-availability {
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
		--pc-border: var(--accent);
		color: var(--accent);
	}

	.deck-availability[data-ok="false"] {
		--pc-border: var(--danger);
		color: var(--danger);
	}

	.deck-availability-small {
		font-size: 0.58rem;
	}
</style>
