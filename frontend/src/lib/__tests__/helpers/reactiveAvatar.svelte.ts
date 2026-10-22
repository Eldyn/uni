/**
 * @file reactiveAvatar.svelte.ts
 * @brief Signal-backed state for the avatar store test double.
 *
 * The top bar reads `storeAvatar.loadout`, so the mock must be reactive for a
 * hydration test to observe the new avatar on screen.
 */

export const avatarState = $state<{ loadout: unknown; status: string }>({
	loadout: null,
	status: "idle"
});
