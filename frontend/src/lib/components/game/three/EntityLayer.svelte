<!-- The entity layer: ticks the cosmetic entity runtime once per frame and
     renders one camera-facing visual per live entity. It shares the runtime
     instance with the card registry, so `spawnEntity` steps and this layer
     always see the same entities. -->
<script lang="ts">
	import { useTask } from "@threlte/core";
	import type { EntityRuntime } from "../entity/entityRuntime.svelte";
	import EntityInstance from "./EntityInstance.svelte";

	let { runtime }: { runtime: EntityRuntime } = $props();

	let entities = $derived([...runtime.live.values()]);

	useTask((delta) => {
		runtime.tick(delta);
	});
</script>

{#each entities as entity (entity.instanceId)}
	<EntityInstance {entity} />
{/each}
