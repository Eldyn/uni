/**
 * @file navContext.svelte.ts
 * @brief Lets the currently-rendered screen replace the shell nav with its own
 * contextual items: a secondary sidebar on rail layouts and a contextual bottom
 * bar on phones. A screen sets `current` in an $effect on mount and returns a
 * cleanup that sets it back to undefined, so switching screens restores the
 * shell nav and never leaves a stale context behind.
 */

export interface NavContextItem {
	id: string;
	label: string;
	icon: string;
	color?: string;
}

export interface NavContextSearch {
	label: string;
	onOpen: () => void;
}

export interface NavContext {
	items: NavContextItem[];
	/** The highlighted item, or null when the screen shows none of them. */
	activeId: string | null;
	onSelect: (id: string) => void;
	onBack: () => void;
	search?: NavContextSearch;
}

export const BOTTOM_BAR_PRIMARY_COUNT = 4;

export function splitNavItems(
	items: NavContextItem[],
	primaryCount: number = BOTTOM_BAR_PRIMARY_COUNT
): { primary: NavContextItem[]; overflow: NavContextItem[] } {
	return {
		primary: items.slice(0, primaryCount),
		overflow: items.slice(primaryCount)
	};
}

class StoreNavContext {
	current = $state<NavContext | undefined>(undefined);
}

export const storeNavContext = new StoreNavContext();
