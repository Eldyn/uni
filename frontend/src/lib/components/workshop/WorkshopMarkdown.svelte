<!-- A Workshop description. The text is parsed into nodes and drawn as escaped
     text: no `{@html}`, so a bundle cannot add an element or an attribute. A
     link to another site asks first and shows the full URL. -->
<script lang="ts">
	import { storeI18n } from "$stores/i18n.svelte";
	import * as m from "$lib/paraglide/messages.js";
	import { parseMarkdown, type InlineNode } from "$lib/workshop/markdown";

	/** What the server writes for a mod with no description. */
	const SERVER_EMPTY_TEXT = "The author wrote no description.";

	let { source }: { source: string } = $props();

	const locale = $derived(storeI18n.locale);
	const empty = $derived(source.trim() === "" || source.trim() === SERVER_EMPTY_TEXT);
	const blocks = $derived(empty ? [] : parseMarkdown(source));
	let pendingUrl = $state<string | null>(null);
</script>

<div class="workshop-md">
	{#if empty}
		<p class="workshop-md-empty font-tiny">{m.workshop_md_empty({}, { locale })}</p>
	{/if}

	{#each blocks as block, index (index)}
		{#if block.kind === "heading"}
			{#if block.level === 2}
				<h3 class="workshop-md-h">{@render inlines(block.inline)}</h3>
			{:else}
				<h4 class="workshop-md-h">{@render inlines(block.inline)}</h4>
			{/if}
		{:else if block.kind === "paragraph"}
			<p>{@render inlines(block.inline)}</p>
		{:else if block.kind === "list"}
			{#if block.ordered}
				<ol>
					{#each block.items as item, itemIndex (itemIndex)}
						<li>{@render inlines(item)}</li>
					{/each}
				</ol>
			{:else}
				<ul>
					{#each block.items as item, itemIndex (itemIndex)}
						<li>{@render inlines(item)}</li>
					{/each}
				</ul>
			{/if}
		{:else}
			<pre class="workshop-md-pre"><code>{block.text}</code></pre>
		{/if}
	{/each}

	{#if pendingUrl}
		<div
			class="workshop-md-leave pixel-bordered"
			role="alertdialog"
			aria-labelledby="md-leave-title"
		>
			<p id="md-leave-title" class="workshop-md-leave-title">
				{m.workshop_md_leaving({}, { locale })}
			</p>
			<p class="workshop-md-url font-tiny">{pendingUrl}</p>
			<div class="workshop-md-leave-actions">
				<a
					class="btn"
					href={pendingUrl}
					target="_blank"
					rel="noopener noreferrer"
					onclick={() => (pendingUrl = null)}>{m.workshop_md_open_link({}, { locale })}</a
				>
				<button type="button" class="btn-secondary" onclick={() => (pendingUrl = null)}>
					{m.workshop_md_stay({}, { locale })}
				</button>
			</div>
		</div>
	{/if}
</div>

{#snippet inlines(nodes: InlineNode[])}
	{#each nodes as node, index (index)}
		{#if node.kind === "bold"}
			<strong>{node.text}</strong>
		{:else if node.kind === "italic"}
			<em>{node.text}</em>
		{:else if node.kind === "code"}
			<code class="workshop-md-code">{node.text}</code>
		{:else if node.kind === "link"}
			{#if node.target === "internal"}
				<a class="workshop-md-link" href={node.href} rel="noopener noreferrer">{node.text}</a>
			{:else}
				<button type="button" class="workshop-md-link" onclick={() => (pendingUrl = node.href)}
					>{node.text}</button
				>
			{/if}
		{:else}
			{node.text}
		{/if}
	{/each}
{/snippet}

<style>
	.workshop-md {
		display: flex;
		flex-direction: column;
		gap: var(--space-2);
		min-width: 0;
		overflow-wrap: anywhere;
		color: var(--text);
	}

	.workshop-md p,
	.workshop-md ul,
	.workshop-md ol {
		margin: 0;
	}

	.workshop-md ul,
	.workshop-md ol {
		padding-left: var(--space-5);
	}

	.workshop-md-h {
		margin: var(--space-2) 0 0;
		font-family: var(--pypx);
		font-weight: 800;
		color: var(--text-h);
	}

	.workshop-md-empty {
		margin: 0;
	}

	.workshop-md-code {
		font-family: var(--monogram);
		padding: 0 var(--space-1);
		background: var(--surface-deep);
		color: var(--text-h);
	}

	.workshop-md-pre {
		margin: 0;
		padding: var(--space-3);
		overflow-x: auto;
		background: var(--surface-deep);
		border: 2px solid var(--border);
		font-family: var(--monogram);
		color: var(--text-h);
	}

	.workshop-md-link {
		display: inline;
		padding: 0;
		background: none;
		border: none;
		font: inherit;
		color: var(--accent);
		text-decoration: underline;
		cursor: pointer;
	}

	.workshop-md-leave {
		display: flex;
		flex-direction: column;
		gap: var(--space-2);
		padding: var(--space-3);
		--pc-fill: var(--surface-deep);
		--pc-border: var(--gold);
	}

	.workshop-md-leave-title {
		margin: 0;
		font-family: var(--pypx);
		font-weight: 800;
		color: var(--gold);
	}

	.workshop-md-url {
		margin: 0;
		overflow-wrap: anywhere;
		color: var(--text-h);
	}

	.workshop-md-leave-actions {
		display: flex;
		flex-wrap: wrap;
		gap: var(--space-2);
	}

	.workshop-md-leave-actions :global(.btn),
	.workshop-md-leave-actions :global(.btn-secondary) {
		display: inline-flex;
		align-items: center;
		min-height: 44px;
	}
</style>
