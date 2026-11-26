<!-- One contribution-sprite plane over a card face. The plane takes the shared
     sprite material for its texture and pass flags, so its tint and opacity ride
     in the geometry colour instead of in material uniforms. -->
<script lang="ts">
	import { T } from "@threlte/core";
	import { onDestroy } from "svelte";
	import { Color, type BufferGeometry, type MeshBasicMaterial, type Texture } from "three";
	import { CARD_HEIGHT, CARD_WIDTH } from "./units";
	import {
		CardMaterialHold,
		cardMaterialParts,
		fallbackCardMaterial
	} from "./cardMaterialStore.svelte";
	import { ensureCardAttributes, writeVertexColor } from "./cardPlaneAttributes";

	let {
		texture,
		tint = "#ffffff",
		opacity = 1,
		transparent = false,
		depthTest = true,
		positionZ = 0,
		renderOrder = 0
	}: {
		texture: Texture;
		tint?: string | Color;
		opacity?: number;
		transparent?: boolean;
		depthTest?: boolean;
		positionZ?: number;
		renderOrder?: number;
	} = $props();

	const hold = new CardMaterialHold();
	const color = new Color();
	let geometry = $state<BufferGeometry>();
	let material = $state.raw<MeshBasicMaterial>(fallbackCardMaterial);

	$effect(() => {
		material = hold.acquire("sprite", cardMaterialParts.sprite(texture, transparent, depthTest), {
			map: texture,
			alphaTest: 0.5,
			transparent,
			depthTest,
			depthWrite: false
		});
	});

	$effect(() => {
		const target = geometry;
		const alpha = opacity;
		if (!target) return;
		color.set(tint);
		ensureCardAttributes(target);
		writeVertexColor(target, color, alpha);
	});

	onDestroy(() => hold.release());
</script>

<T.Mesh position.z={positionZ} {renderOrder} {material}>
	<T.PlaneGeometry args={[CARD_WIDTH, CARD_HEIGHT]} bind:ref={geometry} />
</T.Mesh>
