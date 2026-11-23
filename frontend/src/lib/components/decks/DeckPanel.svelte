<!-- A full-panel Decks state: loading, empty, guest, unavailable, not found or
     an error. The panel is the whole answer, never a hidden wait behind it. -->
<script lang="ts">
	import type { Snippet } from "svelte";

	let {
		title,
		body = "",
		tone = "neutral",
		action,
		children
	}: {
		title: string;
		body?: string;
		/** `danger` paints the title in the danger token. */
		tone?: "neutral" | "danger";
		/** Rendered under the body, usually one or two buttons. */
		action?: Snippet;
		children?: Snippet;
	} = $props();
</script>

<div class="deck-panel pixel-bordered" data-tone={tone} role="status">
	<p class="deck-panel-title">{title}</p>
	{#if body}
		<p class="deck-panel-body">{body}</p>
	{/if}
	{@render children?.()}
	{#if action}
		<div class="deck-panel-actions">{@render action()}</div>
	{/if}
</div>

<style>
	.deck-panel {
		display: flex;
		flex-direction: column;
		gap: var(--space-2);
		align-items: flex-start;
		padding: var(--space-4);
		--pc-fill: var(--surface-deep);
		--pc-border: var(--border);
	}

	.deck-panel[data-tone="danger"] {
		--pc-border: var(--danger);
	}

	.deck-panel-title {
		margin: 0;
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 1rem;
		letter-spacing: 0.06em;
		text-transform: uppercase;
		color: var(--text-h);
	}

	.deck-panel[data-tone="danger"] .deck-panel-title {
		color: var(--danger);
	}

	.deck-panel-body {
		margin: 0;
		font-family: var(--tiny);
		font-size: var(--text-small);
		color: var(--text);
	}

	.deck-panel-actions {
		display: flex;
		flex-wrap: wrap;
		gap: var(--space-2);
	}
</style>
