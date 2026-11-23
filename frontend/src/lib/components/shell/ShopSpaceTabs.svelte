<!-- The Shop space's four tabs: Shop, My Collection, the Workshop and Decks.
     They replace the old two-way title swap, so every tab stays one click
     away. Wide layouts show the full label; the phone bottom-bar layout shows
     the icon and a three-letter mark instead (SHP / COL / WRK / DCK). -->
<script lang="ts">
	import { storeNavigation, pathForScreen } from "$stores/navigation.svelte";
	import type { AppScreen } from "$stores/navigation.svelte";
	import { storeI18n } from "$stores/i18n.svelte";
	import * as m from "$lib/paraglide/messages.js";

	interface SpaceTab {
		screen: AppScreen;
		label: string;
		mark: string;
		icon: string;
	}

	const locale = $derived(storeI18n.locale);

	const tabs = $derived<SpaceTab[]>([
		{
			screen: "shop",
			label: m.shop_space_tab_shop({}, { locale }),
			mark: m.shop_space_mark_shop({}, { locale }),
			icon: "pixelart-icons-font-credit-card"
		},
		{
			screen: "collection",
			label: m.shop_space_tab_collection({}, { locale }),
			mark: m.shop_space_mark_collection({}, { locale }),
			icon: "pixelart-icons-font-briefcase"
		},
		{
			screen: "workshop",
			label: m.shop_space_tab_workshop({}, { locale }),
			mark: m.shop_space_mark_workshop({}, { locale }),
			icon: "pixelart-icons-font-box"
		},
		{
			screen: "decks",
			label: m.shop_space_tab_decks({}, { locale }),
			mark: m.shop_space_mark_decks({}, { locale }),
			icon: "pixelart-icons-font-grid-3x3"
		}
	]);

	function open(event: MouseEvent, screen: AppScreen): void {
		event.preventDefault();
		storeNavigation.goto(screen, { replace: true });
	}
</script>

<nav class="shop-space-tabs" aria-label={m.shop_space_tabs_label({}, { locale })}>
	{#each tabs as tab (tab.screen)}
		<a
			href={pathForScreen(tab.screen)}
			class="shop-space-tab pixel-bordered"
			aria-current={storeNavigation.current === tab.screen ? "page" : undefined}
			title={tab.label}
			onclick={(event) => open(event, tab.screen)}
		>
			<i class="pia {tab.icon} shop-space-tab-icon" aria-hidden="true"></i>
			<span class="shop-space-tab-label">{tab.label}</span>
			<span class="shop-space-tab-mark" aria-hidden="true">{tab.mark}</span>
		</a>
	{/each}
</nav>

<style>
	.shop-space-tabs {
		display: flex;
		flex: 0 1 auto;
		align-items: stretch;
		gap: var(--space-1);
		min-width: 0;
		overflow-x: auto;
	}

	.shop-space-tab {
		display: flex;
		align-items: center;
		justify-content: center;
		gap: var(--space-2);
		min-width: 44px;
		min-height: 44px;
		padding: 0 var(--space-3);
		color: var(--text);
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 0.8rem;
		line-height: 1.1;
		letter-spacing: 0.06em;
		text-transform: uppercase;
		text-decoration: none;
		white-space: nowrap;
		cursor: pointer;
		--pc-fill: var(--surface-deep);
		--pc-border: var(--border);
	}

	.shop-space-tab:hover,
	.shop-space-tab:focus-visible {
		color: var(--text-h);
		--pc-border: var(--accent);
	}

	.shop-space-tab[aria-current="page"] {
		color: var(--accent);
		--pc-border: var(--accent);
	}

	.shop-space-tab-icon {
		font-size: 1.25rem;
	}

	.shop-space-tab-mark {
		display: none;
	}

	/* Phone bottom-bar layout: four marks share the row with the identity
	   button, so the full labels give way to the icon and mark. */
	@media (max-width: 767px) and (min-height: 600px) {
		.shop-space-tab {
			flex-direction: column;
			gap: 0;
			padding: 0 var(--space-2);
		}

		.shop-space-tab-label {
			display: none;
		}

		.shop-space-tab-mark {
			display: block;
			font-family: var(--micro);
			font-size: 0.6rem;
			line-height: 1;
			letter-spacing: 0.04em;
		}
	}
</style>
