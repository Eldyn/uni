<!-- One live entity: a camera-facing quad for an emoji or sprite visual, or a
     verified glTF model instance. A model renders only after the trust cache
     returns bytes matching the published hash; otherwise it draws nothing. -->
<script lang="ts">
	import EntityModel from "./EntityModel.svelte";
	import EntityShader from "./EntityShader.svelte";
	import EntitySprite from "./EntitySprite.svelte";
	import { entityVisual } from "../entity/entityVisual";
	import type { Entity } from "../entity/registry";

	let { entity }: { entity: Entity } = $props();

	const visual = entityVisual(entity);
</script>

{#if visual?.kind === "model"}
	<EntityModel {entity} {visual} />
{:else if visual?.kind === "shader"}
	<EntityShader {entity} {visual} />
{:else if visual?.kind === "sprite" || visual?.kind === "emoji"}
	<EntitySprite {entity} {visual} />
{/if}
