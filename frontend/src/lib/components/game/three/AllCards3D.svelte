<!-- The one {#each} that mounts a CardView3D for every card in the game, idle
     or mid-transition alike — real entries (hand + discard cards) never
     disappear from CardRegistry.activeFlights once created, so there is only
     ever one render site per card id. Each card owns its own snapshots (see
     CardView3D); this component only keeps the draw order, the registry tick
     and the shared shadow batches. -->
<script lang="ts">
	import { useTask } from "@threlte/core";
	import type { CurrentWritable } from "@threlte/core";
	import type { Camera } from "three";
	import { useCardRegistry } from "../animation/cardRegistry.svelte";
	import { bumpFlush, flushProbeEnabled } from "../animation/flushProbe";
	import CardView3D from "./CardView3D.svelte";
	import CardShadowInstances from "./CardShadowInstances.svelte";

	let { camera }: { camera?: CurrentWritable<Camera> } = $props();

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
</script>

{#each cardRegistry.activeFlights as handle (handle.id)}
	<CardView3D {handle} />
{/each}
<!-- Mounted after the cards so its frame task runs after the registry tick. -->
<CardShadowInstances {camera} />
