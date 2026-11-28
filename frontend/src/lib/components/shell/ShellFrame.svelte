<script lang="ts">
	import TopBar from "./TopBar.svelte";
	import NavBar from "./NavBar.svelte";
	import ContextSidebar from "./ContextSidebar.svelte";
	import ContextBottomBar from "./ContextBottomBar.svelte";
	import type { Snippet } from "svelte";
	import { onMount } from "svelte";
	import { initKeyboardAccelerators } from "$lib/actions/keyboardAccelerators";
	import { whenIdle } from "$lib/utils/idle";
	import { loadShopBackdrop } from "./shopBackdropLoader";
	import { storeNavContext } from "$stores/navContext.svelte";
	import { storeMenu } from "$stores/menu.svelte";
	import { storeNavigation, type AppScreen } from "$stores/navigation.svelte";

	let { children }: { children: Snippet } = $props();

	// INFO: one owner, so moving between these screens keeps the same WebGL2
	// context instead of rebuilding the canvas, shaders and textures.
	const BACKDROP_DIM: Partial<Record<AppScreen, number>> = {
		shop: 0.15,
		collection: 0.45,
		lobby: 0.3,
		lobbies: 0.3,
		decks: 0.35,
		workshop: 0.35
	};
	const backdropDim = $derived(BACKDROP_DIM[storeNavigation.current]);

	const hasContext = $derived(storeNavContext.current !== undefined);
	let contextMoreOpen = $state(false);

	// The bar unmounts with its context, so its bound sheet state must not
	// outlive it (or reopen the sheet when the next context mounts).
	$effect(() => {
		if (!hasContext) contextMoreOpen = false;
	});

	// INFO: the title swap jumps Shop -> Collection with the More sheet open;
	// the next screen's sheet must not open with the last screen's items.
	$effect(() => {
		void storeNavigation.current;
		contextMoreOpen = false;
	});

	// INFO: the chat launcher is fixed bottom-right and would cover the menu
	// grid or the More sheet. Single owner so neither clears the other's flag.
	$effect(() => {
		document.body.toggleAttribute("data-menu-open", storeMenu.isOpen || contextMoreOpen);
		return () => document.body.removeAttribute("data-menu-open");
	});

	onMount(() => {
		const stopAccelerators = initKeyboardAccelerators();
		let mounted = true;
		void whenIdle().then(() => {
			if (mounted) void loadShopBackdrop();
		});
		return () => {
			mounted = false;
			stopAccelerators?.();
		};
	});
</script>

<div class="shell-frame">
	<TopBar />
	<div class="shell-body">
		<NavBar {hasContext} />
		{#if storeNavContext.current}
			<!-- Before the rail in source so column-reverse puts it at the very
			     bottom; only one of the two is ever visible. -->
			<div class="shell-context-bottom">
				{#key storeNavigation.current}
					<ContextBottomBar context={storeNavContext.current} bind:moreOpen={contextMoreOpen} />
				{/key}
			</div>
			<div class="shell-context-rail">
				<ContextSidebar context={storeNavContext.current} />
			</div>
		{/if}
		<main class="shell-content">
			{#if backdropDim !== undefined}
				{#await loadShopBackdrop() then { default: ShopBackdrop }}
					<ShopBackdrop dim={backdropDim} />
				{/await}
			{/if}
			{@render children()}
		</main>
	</div>
</div>

<style>
	.shell-frame {
		display: flex;
		flex-direction: column;
		height: 100%;
		width: 100%;
	}
	.shell-body {
		display: flex;
		flex: 1;
		min-height: 0;
		/* Bottom-bar layouts stack nav below content; rail layouts sit it
		   beside content. Order flips at the same breakpoint NavBar itself
		   switches shape at, so the two never disagree. */
		flex-direction: column-reverse;
	}
	.shell-content {
		flex: 1;
		min-height: 0;
		overflow-y: auto;
	}
	.shell-context-rail,
	.shell-context-bottom {
		flex: none;
		min-height: 0;
	}

	@media (max-width: 767px) and (min-height: 600px) {
		.shell-context-rail {
			display: none;
		}
	}

	@media (min-width: 768px), (max-height: 599px) {
		.shell-body {
			flex-direction: row;
		}
		.shell-context-bottom {
			display: none;
		}
	}
</style>
