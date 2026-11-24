<script lang="ts">
	import { splitNavItems } from "$stores/navContext.svelte";
	import type { NavContext } from "$stores/navContext.svelte";
	import { clickOutside } from "$components/common/actions/clickOutside";
	import TileGrid from "./TileGrid.svelte";
	import type { GridTile } from "./TileGrid.svelte";
	import { storeI18n } from "$stores/i18n.svelte";
	import * as m from "$lib/paraglide/messages.js";

	let { context, moreOpen = $bindable(false) }: { context: NavContext; moreOpen?: boolean } =
		$props();

	const split = $derived(splitNavItems(context.items));
	const overflowTiles = $derived<GridTile[]>(
		split.overflow.map((item) => ({
			id: item.id,
			label: item.label,
			icon: item.icon,
			active: item.id === context.activeId
		}))
	);
	const overflowActive = $derived(split.overflow.some((item) => item.id === context.activeId));

	let moreButton = $state<HTMLButtonElement>();

	function closeMore() {
		moreOpen = false;
	}

	// The sheet unmounts on close, so focus inside it would fall to <body>.
	function closeMoreToButton() {
		closeMore();
		moreButton?.focus();
	}

	function selectOverflow(id: string) {
		closeMoreToButton();
		context.onSelect(id);
	}

	function handleMoreKeydown(event: KeyboardEvent) {
		if (event.key !== "Escape" || !moreOpen) return;
		closeMoreToButton();
	}
</script>

<!-- Phone-portrait replacement for the primary NavBar while a screen owns the
     nav: [search?] [primary items] [More?] [Back], Back pinned bottom-right. -->
<nav aria-label={m.nav_ctx_label({}, { locale: storeI18n.locale })} class="shell-context-bar">
	{#if context.search}
		<button
			type="button"
			class="shell-context-bar-item"
			title={context.search.label}
			onclick={context.search.onOpen}
		>
			<i class="pia pixelart-icons-font-search text-xl leading-none" aria-hidden="true"></i>
			<span class="shell-context-bar-label"
				>{m.nav_ctx_search({}, { locale: storeI18n.locale })}</span
			>
		</button>
	{/if}

	{#each split.primary as item (item.id)}
		<button
			type="button"
			class="shell-context-bar-item"
			style="--nav-item-color: {item.color ?? 'var(--accent)'}"
			aria-current={item.id === context.activeId ? "page" : undefined}
			onclick={() => context.onSelect(item.id)}
		>
			<i class="pia {item.icon} text-xl leading-none" aria-hidden="true"></i>
			<span class="shell-context-bar-label">{item.label}</span>
		</button>
	{/each}

	{#if split.overflow.length > 0}
		<!-- svelte-ignore a11y_no_static_element_interactions -- wrapper only
		     anchors the sheet and catches Escape bubbling from the grid. -->
		<div class="shell-context-bar-more" use:clickOutside={closeMore} onkeydown={handleMoreKeydown}>
			<button
				type="button"
				bind:this={moreButton}
				class="shell-context-bar-item"
				aria-current={overflowActive ? "page" : undefined}
				aria-haspopup="menu"
				aria-expanded={moreOpen}
				onclick={() => (moreOpen = !moreOpen)}
			>
				<i class="pia pixelart-icons-font-more-horizontal text-xl leading-none" aria-hidden="true"
				></i>
				<span class="shell-context-bar-label"
					>{m.nav_ctx_more({}, { locale: storeI18n.locale })}</span
				>
			</button>
			{#if moreOpen}
				<div class="shell-context-more-sheet">
					<TileGrid
						tiles={overflowTiles}
						ariaLabel={m.nav_ctx_more({}, { locale: storeI18n.locale })}
						onSelect={selectOverflow}
					/>
				</div>
			{/if}
		</div>
	{/if}

	<button
		type="button"
		class="shell-context-bar-item shell-context-bar-back"
		onclick={context.onBack}
	>
		<i class="pia pixelart-icons-font-corner-up-left text-xl leading-none" aria-hidden="true"></i>
		<span class="shell-context-bar-label">{m.nav_ctx_back({}, { locale: storeI18n.locale })}</span>
	</button>
</nav>

<style>
	.shell-context-bar {
		position: relative;
		z-index: 10;
		display: flex;
		background: var(--bg);
		border-top: 2px solid var(--border);
	}

	.shell-context-bar-more {
		position: relative;
		display: flex;
		flex: 1;
		min-width: 0;
	}

	/* Mirrors the bottom-bar .shell-navbar-item: icon over label, neutral text
	   by default, the item's own colour when hovered or active, 3px top bar. */
	.shell-context-bar-item {
		flex: 1;
		min-width: 0;
		display: flex;
		flex-direction: column;
		align-items: center;
		justify-content: center;
		gap: var(--space-1);
		min-height: 44px;
		padding: var(--space-2) var(--space-1);
		position: relative;
		background: transparent;
		border: none;
		color: var(--text);
		cursor: pointer;
	}
	.shell-context-bar-item:hover,
	.shell-context-bar-item:focus-visible,
	.shell-context-bar-item[aria-current="page"] {
		color: var(--nav-item-color, var(--accent));
	}
	.shell-context-bar-item[aria-current="page"]::after {
		content: "";
		position: absolute;
		inset: 0 var(--space-2) auto var(--space-2);
		height: 3px;
		background: var(--nav-item-color, var(--accent));
	}

	/* Exit, not a section: set apart from the items by a divider. */
	.shell-context-bar-back {
		flex: none;
		min-width: var(--navbar-height, 56px);
		border-left: 2px solid var(--border);
	}

	/* INFO: a narrow bar lets a long label wrap under its icon instead of
	   truncating it; the item's min-height keeps the 44px touch target. */
	.shell-context-bar-label {
		max-width: 100%;
		overflow-wrap: anywhere;
		font-family: var(--tiny);
		font-size: var(--text-small);
		line-height: 1.1;
		text-align: center;
	}

	/* Same sheet placement as NavBar's .menu-grid-popover: fixed above the bar,
	   right-aligned. The offset lives in a custom property for jsdom's sake. */
	.shell-context-more-sheet {
		--menu-sheet-bottom: calc(var(--navbar-height, 56px) + var(--space-2));
		position: fixed;
		right: var(--space-2);
		bottom: var(--menu-sheet-bottom);
		z-index: 100;
		background: var(--bg);
		border: 2px solid var(--border);
	}

	@media (prefers-reduced-motion: no-preference) {
		/* 12fps discrete steps: 0.25s * 12fps = 3 steps, same as the NavBar. */
		.shell-context-bar-item {
			transition: color 0.25s steps(3, end);
		}
	}
</style>
