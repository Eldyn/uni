<!-- The one {#each} that mounts a CardView3D for every card in the game, idle
     or mid-transition alike — real entries (hand + discard cards) never
     disappear from CardRegistry.activeFlights once created, so there is only
     ever one render site per card id. Each card owns its own snapshots (see
     CardView3D); this component only keeps the draw order, the registry tick
     and the shared shadow silhouette. -->
<script lang="ts">
	import { useTask } from "@threlte/core";
	import { useCardRegistry } from "../animation/cardRegistry.svelte";
	import { bumpFlush, flushProbeEnabled } from "../animation/flushProbe";
	import CardView3D from "./CardView3D.svelte";
	import { loadSilhouette } from "./textures";

	const cardRegistry = useCardRegistry();

	// One count per re-render of the card list itself; a repeated snapshot must
	// leave this at zero. The length and every id are read on purpose: tracking
	// the array property alone misses a push or a splice.
	$effect(() => {
		if (!flushProbeEnabled()) return;
		const flights = cardRegistry.activeFlights;
		void flights.length;
		for (const handle of flights) void handle.id;
		bumpFlush("allCardsRuns");
	});

	useTask((delta) => {
		cardRegistry.tick(delta);
		// The entity runtime ticks in <EntityLayer>, next to the entities it
		// draws, against this same shared instance.
	});

	let shadowTexture = $state<import("three").Texture | null>(null);
	$effect(() => {
		let cancelled = false;
		loadSilhouette("/assets/cards/background.png").then((t) => {
			if (!cancelled) shadowTexture = t;
		});
		return () => {
			cancelled = true;
		};
	});
</script>

{#each cardRegistry.activeFlights as handle (handle.id)}
	<CardView3D {handle} {shadowTexture} />
{/each}
