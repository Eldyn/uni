<script lang="ts">
	import { setContext } from "svelte";
	import type { Scene } from "three";
	import AtlasLayerMesh from "$components/game/three/AtlasLayerMesh.svelte";
	import type { AtlasEntry } from "$components/game/three/cardFaceAtlas";
	import { PARENT_KEY } from "./realThree";

	let {
		scene,
		entry,
		slot = "border",
		color = "#ffffff",
		opacity = 1,
		transparent = false,
		depthWrite = true,
		depthTest = true,
		alphaTest = 0.5
	}: {
		scene: Scene;
		entry: AtlasEntry;
		slot?: string;
		color?: string;
		opacity?: number;
		transparent?: boolean;
		depthWrite?: boolean;
		depthTest?: boolean;
		alphaTest?: number;
	} = $props();

	setContext(PARENT_KEY, scene);
</script>

<AtlasLayerMesh
	{entry}
	{slot}
	{color}
	{opacity}
	{transparent}
	{depthWrite}
	{depthTest}
	{alphaTest}
	positionZ={0.005}
/>
