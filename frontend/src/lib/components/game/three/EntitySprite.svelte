<!-- One live sprite or emoji entity. A sheet uses a per-entity texture clone
     so the shared image cache stays immutable; an invalid sheet falls back to
     the whole texture. A failed URL draws nothing. -->
<script lang="ts">
	import { T, useTask } from "@threlte/core";
	import { Billboard } from "@threlte/extras";
	import { onDestroy } from "svelte";
	import { DoubleSide, Group, type Texture } from "three";
	import { storeAnimation } from "$stores/animation.svelte";
	import { entityPose, type EntityVisual } from "../entity/entityVisual";
	import { frameIndexAt, sheetClip } from "../entity/spriteSheet";
	import type { Entity } from "../entity/registry";
	import { assetOrigin, isAllowedAssetUrl } from "./assetTrust";
	import { assetTextures, contentHashFromUrl } from "./assetTextures";
	import { applyFrame, createSheetView } from "./spriteSheetView";

	type SpriteVisual = Extract<EntityVisual, { kind: "sprite" }>;
	type EmojiVisual = Extract<EntityVisual, { kind: "emoji" }>;

	let { entity, visual }: { entity: Entity; visual: SpriteVisual | EmojiVisual } = $props();

	function sourceTexture(): Texture | null {
		if (visual.kind === "emoji") {
			return typeof document === "undefined" ? null : assetTextures.getGlyph(visual.glyph);
		}
		if (!isAllowedAssetUrl(visual.url, assetOrigin())) return null;
		try {
			return assetTextures.getImage(
				visual.hash ?? contentHashFromUrl(visual.url) ?? visual.url,
				visual.url
			);
		} catch {
			return null;
		}
	}

	const source = sourceTexture();
	const sheet = visual.kind === "sprite" ? visual.sheet : undefined;
	const view = source !== null && sheet !== undefined ? createSheetView(source) : source;
	let activeClip = sheet === undefined ? null : sheetClip(sheet, visual.animation);
	let activeLoop = activeClip?.loop ?? true;
	let activeSpeed = 1;
	let lastToken = 0;

	if (sheet !== undefined && activeClip === null) {
		console.warn("EntitySprite: unknown sheet clip; holding frame 0.", visual.animation);
	}
	if (view !== null && sheet !== undefined) {
		applyFrame(view, sheet, activeClip === null ? 0 : frameIndexAt(activeClip, 0));
	}

	let elapsed = 0;
	let group = $state<Group>();
	let inner = $state<Group>();

	function clampSpeed(value: unknown): number {
		return typeof value === "number" && Number.isFinite(value)
			? Math.min(Math.max(value, 0), 4)
			: 1;
	}

	useTask((delta) => {
		if (group !== undefined && inner !== undefined) {
			const pose = entityPose(entity);
			group.position.set(pose.position[0], pose.position[1], pose.position[2]);
			inner.rotation.set(pose.rotation[0], pose.rotation[1], pose.rotation[2]);
		}
		const request = entity.state.animation as
			{ name?: unknown; loop?: unknown; speed?: unknown; token?: unknown } | undefined;
		if (sheet !== undefined && typeof request?.token === "number" && request.token !== lastToken) {
			lastToken = request.token;
			const next = sheetClip(sheet, typeof request.name === "string" ? request.name : undefined);
			if (next === null) {
				console.warn(`EntitySprite: unknown clip "${request.name}" — keeping the frame.`);
			} else {
				activeClip = next;
				activeLoop = request.loop !== "once";
				activeSpeed = clampSpeed(request.speed);
				elapsed = 0;
			}
		}
		if (view !== null && sheet !== undefined && activeClip !== null) {
			if (storeAnimation.enabled) {
				elapsed += delta * Math.max(0.1, storeAnimation.speedMultiplier) * activeSpeed;
				const timed = { ...activeClip, loop: activeLoop };
				applyFrame(view, sheet, frameIndexAt(timed, elapsed));
			}
		}
	});

	onDestroy(() => {
		if (view !== null && view !== source) view.dispose();
	});
</script>

{#if view !== null}
	<Billboard bind:ref={group}>
		<T.Group bind:ref={inner}>
			<T.Mesh>
				<T.PlaneGeometry args={[visual.size, visual.size]} />
				<T.MeshBasicMaterial
					map={view}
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
