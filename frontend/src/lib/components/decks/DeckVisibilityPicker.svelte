<!-- The three deck visibility choices as one radio group. The parent owns the
     value, so the picker never invents a visibility. -->
<script lang="ts">
	import { storeI18n } from "$stores/i18n.svelte";
	import * as m from "$lib/paraglide/messages.js";
	import type { DeckVisibility } from "$stores/decksStore.svelte";

	let {
		value,
		pending = false,
		onselect
	}: {
		value: DeckVisibility;
		pending?: boolean;
		onselect: (visibility: DeckVisibility) => void;
	} = $props();

	const locale = $derived(storeI18n.locale);
	const OPTIONS: DeckVisibility[] = ["private", "friends", "public"];

	function label(option: DeckVisibility): string {
		if (option === "public") return m.decks_visibility_public({}, { locale });
		if (option === "friends") return m.decks_visibility_friends({}, { locale });
		return m.decks_visibility_private({}, { locale });
	}

	const arrowKeys = new Set(["ArrowLeft", "ArrowRight", "ArrowUp", "ArrowDown", "Home", "End"]);

	/** Arrow keys move the pick between choices, as in a radio group. */
	function onkeydown(event: KeyboardEvent): void {
		if (!arrowKeys.has(event.key)) return;
		event.preventDefault();
		const index = Math.max(0, OPTIONS.indexOf(value));
		const next =
			event.key === "Home"
				? 0
				: event.key === "End"
					? OPTIONS.length - 1
					: (index +
							(event.key === "ArrowLeft" || event.key === "ArrowUp" ? -1 : 1) +
							OPTIONS.length) %
						OPTIONS.length;
		onselect(OPTIONS[next]);
		const group = (event.currentTarget as HTMLElement).parentElement;
		group?.querySelectorAll<HTMLElement>('[role="radio"]')[next]?.focus();
	}
</script>

<div class="deck-visibility" role="radiogroup" aria-label={m.decks_visibility({}, { locale })}>
	{#each OPTIONS as option (option)}
		<button
			type="button"
			class="deck-visibility-option pixel-bordered"
			role="radio"
			aria-checked={option === value}
			tabindex={option === value ? 0 : -1}
			disabled={pending}
			onclick={() => onselect(option)}
			{onkeydown}
		>
			{label(option)}
		</button>
	{/each}
</div>

<style>
	.deck-visibility {
		display: flex;
		flex-wrap: wrap;
		gap: var(--space-2);
	}

	.deck-visibility-option {
		min-height: 44px;
		padding: var(--space-2) var(--space-3);
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 0.8rem;
		letter-spacing: 0.06em;
		text-transform: uppercase;
		color: var(--text);
		cursor: pointer;
		--pc-fill: var(--surface-deep);
		--pc-border: var(--border);
	}

	.deck-visibility-option:hover,
	.deck-visibility-option:focus-visible {
		color: var(--text-h);
		--pc-border: var(--accent);
	}

	.deck-visibility-option[aria-checked="true"] {
		color: var(--accent);
		--pc-border: var(--accent);
	}

	.deck-visibility-option:disabled {
		opacity: 0.6;
		cursor: progress;
	}
</style>
