<!-- One live entity: a camera-facing quad for an emoji or sprite visual.
     Models are not drawn yet (the model loader is a later slice); an entity
     that only declares `visual.model` renders nothing and stays harmless. -->
<script lang="ts">
	import { T, useTask } from "@threlte/core";
	import { Billboard } from "@threlte/extras";
	import { DoubleSide, Group, type Texture } from "three";
	import { assetOrigin, isAllowedAssetUrl } from "./assetTrust";
	import { assetTextures, contentHashFromUrl } from "./assetTextures";
	import { entityPose, entityVisual } from "../entity/entityVisual";
	import type { Entity } from "../entity/registry";

	let { entity }: { entity: Entity } = $props();

	const visual = entityVisual(entity);

	function textureFor(value: typeof visual): Texture | null {
		if (value === null) return null;
		if (value.kind === "emoji") {
			return typeof document === "undefined" ? null : assetTextures.getGlyph(value.glyph);
		}
		if (!isAllowedAssetUrl(value.url, assetOrigin())) return null;
		try {
			return assetTextures.getImage(
				value.hash ?? contentHashFromUrl(value.url) ?? value.url,
				value.url
			);
		} catch {
			return null;
		}
	}

	const texture = textureFor(visual);
	const size = visual?.size ?? 1;

	let group = $state<Group>();
	let inner = $state<Group>();

	useTask(() => {
		if (!group || !inner) return;
		const pose = entityPose(entity);
		group.position.set(pose.position[0], pose.position[1], pose.position[2]);
		inner.rotation.set(pose.rotation[0], pose.rotation[1], pose.rotation[2]);
	});
</script>

{#if visual !== null && texture !== null}
	<Billboard bind:ref={group}>
		<T.Group bind:ref={inner}>
			<T.Mesh>
				<T.PlaneGeometry args={[size, size]} />
				<T.MeshBasicMaterial
					map={texture}
					transparent
					alphaTest={0.1}
					depthWrite={false}
					toneMapped={false}
					side={DoubleSide}
				/>
			</T.Mesh>
		</T.Group>
	</Billboard>
{/if}
