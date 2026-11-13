<!-- One shop feed as a titled grid: the cards fill as many columns as fit,
     each drawn by the caller's snippet. One card holds the tab stop and the
     arrow keys move it. With no entries the grid shows the empty text. -->
<script lang="ts" generics="Entry extends { id: string }">
	import type { Snippet } from "svelte";
	import { rovingFocus } from "$lib/shop/rovingFocus";

	let {
		title,
		items,
		card,
		empty
	}: {
		title: string;
		items: Entry[];
		/** Draws one entry; the flag is true for the card that holds the tab stop. */
		card: Snippet<[Entry, boolean]>;
		empty: string;
	} = $props();

	const headingId = $props.id();

	let activeIndex = $state(0);
	const tabStop = $derived(Math.min(activeIndex, items.length - 1));

	/** A new feed or a new set of entries starts the tab stop on the first card. */
	const contentKey = $derived(`${title}\n${items.map((entry) => entry.id).join("\n")}`);
	$effect(() => {
		void contentKey;
		activeIndex = 0;
	});
</script>

<section class="feed-grid" aria-labelledby={headingId}>
	<h2 class="feed-title" id={headingId} tabindex="-1">{title}</h2>
	{#if items.length > 0}
		<div
			class="feed-cards"
			role="list"
			aria-labelledby={headingId}
			{@attach rovingFocus({
				selector: "[data-item-id]",
				grid: true,
				onactive: (index) => (activeIndex = index)
			})}
		>
			{#each items as entry, index (entry.id)}
				<div class="feed-slot" role="listitem">
					{@render card(entry, index === tabStop)}
				</div>
			{/each}
		</div>
	{:else}
		<p class="feed-empty font-tiny">{empty}</p>
	{/if}
</section>

<style>
	.feed-grid {
		display: flex;
		flex-direction: column;
		gap: 0.75rem;
		min-width: 0;
	}

	.feed-title {
		margin: 0;
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 1.1rem;
		letter-spacing: 0.08em;
		text-transform: uppercase;
		overflow-wrap: anywhere;
		color: var(--backdrop-text-h);
	}

	.feed-title:focus {
		outline: none;
	}

	.feed-title:focus-visible {
		outline: 2px solid var(--accent);
		outline-offset: 2px;
	}

	.feed-cards {
		display: grid;
		grid-template-columns: repeat(auto-fill, minmax(140px, 1fr));
		gap: 0.75rem;
	}

	.feed-slot {
		display: flex;
		min-width: 0;
	}

	.feed-slot > :global(*) {
		flex: 1;
	}

	.feed-empty {
		margin: 0;
		padding: 2rem 1rem;
		text-align: center;
		color: var(--backdrop-text);
	}
</style>
