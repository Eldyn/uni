<!-- One live entity drawn from a verified glTF model. The cached scene is
     cloned per instance so two dice never share a transform, and a skeleton
     clone keeps skinned models independent. The authored origin is the entity
     anchor; the model is scaled so its largest box dimension is `visual.size`.
     A runtime `animate` request switches the clip with a crossfade. -->
<script lang="ts">
	import { T, useTask, useThrelte } from "@threlte/core";
	import { AnimationMixer, Box3, Group, Vector3, type Object3D } from "three";
	import { clone as cloneSkeleton } from "three/examples/jsm/utils/SkeletonUtils.js";
	import { storeAnimation } from "$stores/animation.svelte";
	import { entityPose, type EntityVisual } from "../entity/entityVisual";
	import type { AnimationRequest } from "../entity/animationRequest";
	import type { Entity } from "../entity/registry";
	import { assetModels, type ModelLease } from "./assetModels";
	import { ModelClipController } from "./modelClipController";
	import { fitScale, parseModelPlayback, type ModelPlayback } from "./modelPlayback";

	let {
		entity,
		visual
	}: {
		entity: Entity;
		visual: Extract<EntityVisual, { kind: "model" }>;
	} = $props();

	const { invalidate } = useThrelte();

	let root = $state<Group>();
	let pivot = $state<Group>();
	let controller: ModelClipController | null = null;
	let model: Object3D | null = null;
	let lease: ModelLease | null = null;
	let lastToken = 0;
	const warned = new Set<string>();

	function warnOnce(key: string, message: string): void {
		if (warned.has(key)) return;
		warned.add(key);
		console.warn(message);
	}

	function playbackFor(request: Partial<AnimationRequest> | undefined): ModelPlayback {
		if (request === undefined) return visual.playback;
		return parseModelPlayback(
			request.loop ?? visual.playback.loop,
			request.speed ?? visual.playback.speed,
			request.fade ?? visual.playback.fade
		);
	}

	$effect(() => {
		if (!root || !pivot) return;
		let cancelled = false;

		void assetModels.acquire(visual.url, visual.hash).then((acquired) => {
			if (acquired === null) return;
			if (cancelled) {
				acquired.release();
				return;
			}
			lease = acquired;
			model = cloneSkeleton(acquired.model.scene);
			const bounds = new Box3().setFromObject(model);
			model.scale.setScalar(fitScale(bounds.getSize(new Vector3()), visual.size));
			pivot.add(model);
			const mixer = new AnimationMixer(model);
			const next = new ModelClipController(mixer, acquired.model.animations);
			controller = next;
			const request = entity.state.animation as Partial<AnimationRequest> | undefined;
			const name = typeof request?.name === "string" ? request.name : visual.animation;
			if (!next.play(name, playbackFor(request))) {
				warnOnce(
					`initial:${String(name)}`,
					`EntityModel: unknown clip "${name}" — keeping the rest pose.`
				);
			}
			lastToken = typeof request?.token === "number" ? request.token : 0;
			invalidate();
		});

		return () => {
			cancelled = true;
			controller?.stop();
			controller = null;
			model?.removeFromParent();
			model = null;
			lease?.release();
			lease = null;
			lastToken = 0;
		};
	});

	useTask((delta) => {
		if (!root || !pivot) return;
		const pose = entityPose(entity);
		root.position.set(pose.position[0], pose.position[1], pose.position[2]);
		root.scale.setScalar(pose.scale);
		pivot.rotation.set(pose.rotation[0], pose.rotation[1], pose.rotation[2]);
		const request = entity.state.animation as Partial<AnimationRequest> | undefined;
		if (controller !== null && typeof request?.token === "number" && request.token !== lastToken) {
			lastToken = request.token;
			const name = typeof request.name === "string" ? request.name : visual.animation;
			if (!controller.play(name, playbackFor(request))) {
				warnOnce(
					`clip:${String(name)}`,
					`EntityModel: unknown clip "${name}" — keeping the current action.`
				);
			}
		}
		if (storeAnimation.enabled) {
			controller?.update(delta * Math.max(0.1, storeAnimation.speedMultiplier));
		}
	});
</script>

<T.Group bind:ref={root}>
	<T.Group bind:ref={pivot} />
</T.Group>
