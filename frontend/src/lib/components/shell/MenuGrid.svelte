<script lang="ts">
	/**
	 * @file MenuGrid.svelte
	 * @brief Tile grid opened by the nav Menu item: Settings, Leaderboard
	 * and My Collection. Positioning is left to the host (NavBar).
	 */
	import { storeMenu } from "$stores/menu.svelte";
	import { storeNavigation } from "$stores/navigation.svelte";
	import type { AppScreen } from "$stores/navigation.svelte";
	import { storeI18n } from "$stores/i18n.svelte";
	import * as m from "$lib/paraglide/messages.js";
	import TileGrid, { type GridTile } from "./TileGrid.svelte";

	interface MenuTile extends GridTile {
		id: AppScreen;
	}

	const TILES = $derived<MenuTile[]>([
		{
			id: "settings",
			label: m.nav_settings({}, { locale: storeI18n.locale }),
			icon: "pixelart-icons-font-settings-cog"
		},
		{
			id: "stats",
			label: m.nav_leaderboard({}, { locale: storeI18n.locale }),
			icon: "pixelart-icons-font-trophy"
		},
		{
			id: "collection",
			label: m.collection_title({}, { locale: storeI18n.locale }),
			icon: "pixelart-icons-font-briefcase"
		}
	]);

	const GRID_LABEL = $derived(m.nav_menu_grid_label({}, { locale: storeI18n.locale }));

	function go(id: string): void {
		const tile = TILES.find((candidate) => candidate.id === id);
		if (!tile) return;
		storeNavigation.goto(tile.id);
		storeMenu.close();
	}
</script>

<TileGrid tiles={TILES} ariaLabel={GRID_LABEL} onSelect={go} />
