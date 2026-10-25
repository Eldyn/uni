<script lang="ts">
	import type { NavContext } from "$stores/navContext.svelte";
	import { storeI18n } from "$stores/i18n.svelte";
	import * as m from "$lib/paraglide/messages.js";

	let { context }: { context: NavContext } = $props();
</script>

<!-- Secondary rail column beside the primary NavBar. No Back item: on rail
     layouts the primary rail itself navigates away from the screen. -->
<nav aria-label={m.nav_ctx_label({}, { locale: storeI18n.locale })} class="shell-context-sidebar">
	{#if context.search}
		<button type="button" class="shell-context-search" onclick={context.search.onOpen}>
			<i class="pia pixelart-icons-font-search text-xl leading-none" aria-hidden="true"></i>
			<span class="shell-context-label">{context.search.label}</span>
		</button>
	{/if}

	{#each context.items as item (item.id)}
		<button
			type="button"
			class="shell-context-item"
			style="--nav-item-color: {item.color ?? 'var(--accent)'}"
			aria-current={item.id === context.activeId ? "page" : undefined}
			onclick={() => context.onSelect(item.id)}
		>
			<i class="pia {item.icon} text-xl leading-none" aria-hidden="true"></i>
			<span class="shell-context-label">{item.label}</span>
		</button>
	{/each}
</nav>

<style>
	.shell-context-sidebar {
		display: flex;
		flex-direction: column;
		flex: none;
		width: 12rem;
		height: 100%;
		overflow-y: auto;
		padding: var(--space-2);
		background: var(--bg);
		border-right: 2px solid var(--border);
	}

	.shell-context-search,
	.shell-context-item {
		display: flex;
		flex-direction: row;
		align-items: center;
		flex: none;
		gap: var(--space-3);
		width: 100%;
		min-height: 44px;
		cursor: pointer;
		text-align: left;
	}

	/* Reads as a text field, not a nav row: inset box with a muted
	   placeholder-style label. The real search UI arrives in a later phase. */
	.shell-context-search {
		margin-bottom: var(--space-2);
		padding: var(--space-2) var(--space-3);
		background: var(--surface-deep);
		border: 2px solid var(--border);
		color: var(--text);
	}
	.shell-context-search:hover,
	.shell-context-search:focus-visible {
		border-color: var(--accent);
		color: var(--text-h);
	}

	/* Mirrors the rail's .shell-navbar-item: neutral text by default, the
	   item's own colour when hovered or active, 3px bar on the left edge. */
	.shell-context-item {
		position: relative;
		padding: var(--space-3) var(--space-4);
		background: transparent;
		border: none;
		color: var(--text);
	}
	.shell-context-item:hover,
	.shell-context-item:focus-visible,
	.shell-context-item[aria-current="page"] {
		color: var(--nav-item-color, var(--accent));
	}
	.shell-context-item[aria-current="page"]::after {
		content: "";
		position: absolute;
		inset: var(--space-2) auto var(--space-2) 0;
		width: 3px;
		background: var(--nav-item-color, var(--accent));
	}

	.shell-context-label {
		min-width: 0;
		overflow: hidden;
		text-overflow: ellipsis;
		white-space: nowrap;
		font-family: var(--tiny);
		font-size: var(--text-small);
	}

	@media (prefers-reduced-motion: no-preference) {
		/* 12fps discrete steps: 0.25s * 12fps = 3 steps, same as the rail. */
		.shell-context-search,
		.shell-context-item {
			transition:
				color 0.25s steps(3, end),
				border-color 0.25s steps(3, end);
		}
	}
</style>
