<!-- One responsive row of customisation tiles: six across at a wide width,
     four at medium and three at narrow. The For you variant places eight
     smaller tiles across a single line. The parent supplies the tiles through
     the snippet. -->
<script lang="ts">
	import type { Snippet } from "svelte";

	let {
		label,
		items,
		showTitle = false,
		emptyLabel = "",
		variant = "default",
		children
	}: {
		label: string;
		items: readonly { id: string }[];
		showTitle?: boolean;
		emptyLabel?: string;
		/** Marks the suggestion row for styling and tests. */
		variant?: "default" | "for-you";
		children: Snippet;
	} = $props();
</script>

{#if items.length > 0}
	<section class="category-row" aria-label={label} data-row={variant}>
		{#if showTitle}
			<h3 class="category-row-title pypx-thick">{label}</h3>
		{/if}
		<div class="category-row-grid">
			{@render children()}
		</div>
	</section>
{:else if emptyLabel}
	<p class="category-row-empty font-tiny">{emptyLabel}</p>
{/if}

<style>
	.category-row {
		display: flex;
		flex-direction: column;
		gap: 0.4rem;
		min-width: 0;
	}

	.category-row-title {
		margin: 0;
		color: var(--text-h);
		letter-spacing: 0.06em;
		text-transform: uppercase;
	}

	.category-row-grid {
		display: grid;
		grid-template-columns: repeat(6, minmax(0, 1fr));
		gap: 0.5rem;
	}

	/* The suggestion row sits above the category grid, so its tiles are smaller
	   and stay on a single line: eight across at every width. */
	.category-row[data-row="for-you"] .category-row-grid {
		grid-template-columns: repeat(8, minmax(0, 1fr));
		gap: 0.4rem;
	}

	.category-row-empty {
		margin: 0;
		color: var(--text);
	}

	@media (max-width: 1200px) {
		.category-row-grid {
			grid-template-columns: repeat(4, minmax(0, 1fr));
		}
	}

	@media (max-width: 900px) {
		.category-row-grid {
			grid-template-columns: repeat(3, minmax(0, 1fr));
		}
	}
</style>
