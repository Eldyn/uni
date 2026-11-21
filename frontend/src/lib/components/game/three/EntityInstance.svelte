<!-- One live entity: a camera-facing quad for an emoji or sprite visual, or a
     verified glTF model instance. A model renders only after the trust cache
     returns bytes matching the published hash; otherwise it draws nothing. -->
<script lang="ts">
	import { T, useTask } from "@threlte/core";
	import { Billboard } from "@threlte/extras";
	import { DoubleSide, Group, type Texture } from "three";
	import { assetOrigin, isAllowedAssetUrl } from "./assetTrust";
	import { assetTextures, contentHashFromUrl } from "./assetTextures";
	import EntityModel from "./EntityModel.svelte";
	import EntityShader from "./EntityShader.svelte";
	import { entityPose, entityVisual } from "../entity/entityVisual";
	import type { Entity } from "../entity/registry";

	let { entity }: { entity: Entity } = $props();

	const visual = entityVisual(entity);

	function textureFor(value: typeof visual): Texture | null {
		if (value === null || value.kind === "model" || value.kind === "shader") return null;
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
	const size = visual?.kind === "model" ? visual.size : (visual?.size ?? 1);

	let group = $state<Group>();
	let inner = $state<Group>();

	useTask(() => {
		if (!group || !inner) return;
		const pose = entityPose(entity);
		group.position.set(pose.position[0], pose.position[1], pose.position[2]);
		inner.rotation.set(pose.rotation[0], pose.rotation[1], pose.rotation[2]);
	});
</script>

{#if visual?.kind === "model"}
	<EntityModel {entity} {visual} />
{:else if visual?.kind === "shader"}
	<EntityShader {entity} {visual} />
{:else if visual !== null && texture !== null}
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
