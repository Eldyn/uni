<script lang="ts">
	import { setContext } from "svelte";
	import type { Scene } from "three";
	import AllCards3D from "$components/game/three/AllCards3D.svelte";
	import { PARENT_KEY } from "./realThree";

	let { scene }: { scene: Scene } = $props();
	setContext(PARENT_KEY, scene);
</script>

<AllCards3D />
