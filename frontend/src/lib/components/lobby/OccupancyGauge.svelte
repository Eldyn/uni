<!-- Proportional lobby-occupancy gauge: always exactly 4 icons regardless of
     `max`, each representing 25% of capacity. Star-rating style: a seat icon
     is clipped left-to-right to its fractional share, so e.g. 3/10 renders as
     one full icon plus one 20%-filled icon. Replaces the old one-icon-per-seat
     PlayerSlotRow rendering, which stopped scaling once lobbies could exceed 4
     seats. -->
<script lang="ts">
	import Avatar from "$components/common/Avatar.svelte";
	import { defaultBodyLoadout, seatLoadout } from "$lib/avatar/randomLoadout";

	const SLOTS = 4;

	let {
		filled,
		max,
		sizeClass = "h-4 w-4",
		gapClass = "gap-1.5",
		seedKey = ""
	}: {
		filled: number;
		max: number;
		sizeClass?: string;
		gapClass?: string;
		/** Lobby id; seeds the look of each seat icon. */
		seedKey?: string;
	} = $props();

	const slotFill = $derived.by((): number[] => {
		const ratio = max > 0 ? filled / max : 0;
		return Array.from({ length: SLOTS }, (_, i) => Math.max(0, Math.min(1, ratio * SLOTS - i)));
	});
</script>

<div
	class="flex items-center {gapClass}"
	role="img"
	aria-label="{filled} of {max} seats filled"
	title="{filled} / {max} seats filled"
>
	{#each slotFill as frac, i (i)}
		<div class="relative {sizeClass}">
			<img
				src="/assets/missing_player.png"
				alt=""
				class="absolute inset-0 h-full w-full object-contain opacity-30"
			/>
			{#if frac > 0}
				<div
					class="clip-fill absolute inset-0 overflow-hidden"
					style="clip-path: inset(0 {(1 - frac) * 100}% 0 0);"
				>
					<Avatar loadout={defaultBodyLoadout(seatLoadout(seedKey, i))} size={16} />
				</div>
			{/if}
		</div>
	{/each}
</div>

<style>
	/* INFO: `sizeClass` sizes these icons responsively (36-48px), so the box
	   fills the square clip-path wrapper; the strip inside AvatarSprite scales
	   with it and keeps its own walk, delay and duration. */
	.clip-fill :global(.avatar-sprite),
	.clip-fill :global(.avatar-placeholder) {
		width: 100% !important;
		height: 100% !important;
	}
</style>
