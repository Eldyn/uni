<!-- The entity layer is the Threlte renderer for the cosmetic entity runtime:
     it ticks that runtime once per frame and renders one camera-facing visual
     per live entity. It shares the runtime instance with the card registry, so
     `spawnEntity` steps and this layer always see the same entities. The
     `EntityRenderer` mount/update/unmount seam in `entity/entityRenderer.ts`
     is reserved for a non-Threlte renderer; this layer draws from `live`. -->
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
