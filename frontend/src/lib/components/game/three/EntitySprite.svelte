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
	import type { AnimationRequest } from "../entity/animationRequest";
	import { frameIndexAt, sheetClip } from "../entity/spriteSheet";
	import type { Entity } from "../entity/registry";
	import { assetOrigin, isAllowedAssetUrl } from "./assetTrust";
	import { assetTextures, contentHashFromUrl } from "./assetTextures";
	import { parseModelPlayback } from "./modelPlayback";
	import { applyFrame, createSheetView } from "./spriteSheetView";

	type SpriteVisual = Extract<EntityVisual, { kind: "sprite" }>;
	type EmojiVisual = Extract<EntityVisual, { kind: "emoji" }>;

	let { entity, visual }: { entity: Entity; visual: SpriteVisual | EmojiVisual } = $props();

	const warned = new Set<string>();
	function warnOnce(key: string, message: string): void {
		if (warned.has(key)) return;
		warned.add(key);
		console.warn(message);
	}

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
	const cloneView = view !== null && view !== source;
	let pendingUpload = cloneView && source !== null && source.image === null;
	if (pendingUpload && view !== null) {
		// INFO: the clone starts before the shared image arrives. Suppress the
		//       "texture marked for update but no image data" warning and bump
		//       the clone once the source resolves.
		view.needsUpdate = false;
	}

	let activeClip = sheet === undefined ? null : sheetClip(sheet, visual.animation);
	let activeLoop = activeClip?.loop ?? true;
	let activeSpeed = 1;
	let lastToken = 0;

	if (sheet !== undefined && activeClip === null) {
		warnOnce(
			`initial:${String(visual.animation)}`,
			"EntitySprite: unknown sheet clip; holding frame 0."
		);
	}
	if (view !== null && sheet !== undefined) {
		applyFrame(view, sheet, activeClip === null ? 0 : frameIndexAt(activeClip, 0));
	}

	let elapsed = 0;
	let group = $state<Group>();
	let inner = $state<Group>();

	useTask((delta) => {
		if (pendingUpload && source !== null && source.image !== null && view !== null) {
			view.needsUpdate = true;
			pendingUpload = false;
		}
		if (group !== undefined && inner !== undefined) {
			const pose = entityPose(entity);
			group.position.set(pose.position[0], pose.position[1], pose.position[2]);
			group.scale.setScalar(pose.scale);
			inner.rotation.set(pose.rotation[0], pose.rotation[1], pose.rotation[2]);
		}
		const request = entity.state.animation as Partial<AnimationRequest> | undefined;
		if (typeof request?.token === "number" && request.token !== lastToken) {
			lastToken = request.token;
			if (sheet === undefined) {
				warnOnce(
					`no-sheet:${String(request.name)}`,
					"EntitySprite: animate ignored; the visual has no sheet."
				);
			} else {
				const next = sheetClip(sheet, typeof request.name === "string" ? request.name : undefined);
				if (next === null) {
					warnOnce(
						`clip:${String(request.name)}`,
						`EntitySprite: unknown clip "${request.name}" — holding the frame.`
					);
					activeClip = null;
				} else {
					const playback = parseModelPlayback(request.loop, request.speed, request.fade);
					activeClip = next;
					activeLoop = playback.loop === "repeat";
					activeSpeed = playback.speed;
					elapsed = 0;
				}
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
		if (cloneView && view !== null) view.dispose();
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
