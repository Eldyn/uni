<script lang="ts">
	import { setContext } from "svelte";
	import type { Scene, Texture } from "three";
	import CardSpritePlane from "$components/game/three/CardSpritePlane.svelte";
	import { PARENT_KEY } from "./realThree";

	let { scene, texture }: { scene: Scene; texture: Texture } = $props();

	setContext(PARENT_KEY, scene);
</script>

<CardSpritePlane {texture} tint="#ff0000" opacity={0.5} positionZ={0.003} />
<CardSpritePlane {texture} tint="#00ff00" opacity={0.25} positionZ={0.004} />
