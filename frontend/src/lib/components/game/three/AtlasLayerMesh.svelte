<!-- One composited atlas layer (background / value / border) drawn as its own
     plane, so mod art can be stacked between the background and the value/border.
     The composite mesh in CardMesh3D bakes all three into one slot,
     which cannot express an inset art layer.

     The plane is a stock `MeshBasicMaterial`: its atlas rect is baked into the
     plane uv and its tint into the vertex colour, so every layer of one render
     state shares one material. Pass flags mirror CardMesh3D's composite face
     mesh: an opaque cutout (`alphaTest`, `transparent` only while dragging) so
     the layer sorts with neighbouring cards by depth and keeps the card's
     rounded-corner silhouette. A `transparent` layer would join the transparent
     pass and draw over opaque neighbour cards regardless of depth (see
     renderOrder.ts). -->
<script lang="ts">
	import { T } from "@threlte/core";
	import { onDestroy } from "svelte";
	import { Color, Vector4, type BufferGeometry, type MeshBasicMaterial } from "three";
	import { CARD_WIDTH, CARD_HEIGHT } from "./units";
	import {
		getAtlasPage,
		ATLAS_PAGE_VERSION,
		entryWithOverride,
		type AtlasEntry
	} from "./cardFaceAtlas";
	import {
		CardMaterialHold,
		cardMaterialParts,
		fallbackCardMaterial
	} from "./cardMaterialStore.svelte";
	import { ensureCardAttributes, writeLayerRect, writeVertexColor } from "./cardPlaneAttributes";
	import type { FaceOverride } from "$components/game/affliction/overrideChannel";

	let {
		entry,
		override,
		slot,
		positionZ = 0,
		renderOrder = 0,
		color = "#ffffff",
		opacity = 1,
		visible = true,
		alphaTest = 0.01,
		transparent = true,
		depthWrite = false,
		depthTest = true
	}: {
		entry: AtlasEntry;
		/** An active `face.override` for the owning card, if any. Its
		 *  `uvRect` re-targets this layer's atlas slot; `undefined` is a no-op. */
		override?: FaceOverride;
		/** The layer this plane draws; part of the shared material's key. */
		slot: string;
		positionZ?: number;
		renderOrder?: number;
		color?: string | Color | readonly [number, number, number];
		opacity?: number;
		visible?: boolean;
		alphaTest?: number;
		transparent?: boolean;
		depthWrite?: boolean;
		depthTest?: boolean;
	} = $props();

	const rect = new Vector4();
	const tint = new Color();
	const hold = new CardMaterialHold();
	let geometry = $state<BufferGeometry>();
	let material = $state.raw<MeshBasicMaterial>(fallbackCardMaterial);

	const resolved = $derived(entryWithOverride(entry, override));

	let texture = $derived.by(() => {
		void ATLAS_PAGE_VERSION.value;
		return getAtlasPage(resolved.page);
	});

	$effect(() => {
		const page = texture;
		const passesDepth = depthTest;
		material = hold.acquire(
			"layer",
			cardMaterialParts.layer(slot, page, transparent, alphaTest, depthWrite, passesDepth),
			{ map: page, alphaTest, transparent, depthTest: passesDepth, depthWrite }
		);
	});

	$effect(() => {
		const target = geometry;
		const layer = resolved;
		const alpha = opacity;
		const colour = color;
		if (!target) return;
		rect.set(layer.u0, layer.v0, layer.u1 - layer.u0, layer.v1 - layer.v0);
		ensureCardAttributes(target);
		writeLayerRect(target, rect);
		// A triple holds working-space values already, so it is written as is;
		// a string or `Color` still goes through the one scratch instance here
		// rather than allocating one per frame.
		if (Array.isArray(colour)) tint.setRGB(colour[0], colour[1], colour[2]);
		else tint.set(colour);
		writeVertexColor(target, tint, alpha);
	});

	onDestroy(() => hold.release());
</script>

{#if visible}
	<T.Mesh position.z={positionZ} {renderOrder} {material}>
		<T.PlaneGeometry args={[CARD_WIDTH, CARD_HEIGHT]} bind:ref={geometry} />
	</T.Mesh>
{/if}
