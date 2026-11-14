<!-- One live entity drawn from a verified glTF model. The cached scene is
     cloned per instance so two dice never share a transform, and a skeleton
     clone keeps skinned models independent. The authored origin is the entity
     anchor; the model is scaled so its largest box dimension is `visual.size`. -->
<script lang="ts">
	import { T, useTask, useThrelte } from "@threlte/core";
	import { AnimationMixer, Box3, Group, Vector3, type Object3D } from "three";
	import { clone as cloneSkeleton } from "three/examples/jsm/utils/SkeletonUtils.js";
	import { entityPose, type EntityVisual } from "../entity/entityVisual";
	import type { Entity } from "../entity/registry";
	import { assetModels } from "./assetModels";
	import { fitScale, selectClip } from "./modelPlayback";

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
	let mixer: AnimationMixer | null = null;
	let model: Object3D | null = null;

	$effect(() => {
		if (!root || !pivot) return;
		let cancelled = false;

		void assetModels.get(visual.url, visual.hash).then((loaded) => {
			if (cancelled || loaded === null) return;
			model = cloneSkeleton(loaded.scene);
			const bounds = new Box3().setFromObject(model);
			model.scale.setScalar(fitScale(bounds.getSize(new Vector3()), visual.size));
			pivot.add(model);
			const clip = selectClip(loaded.animations, visual.animation);
			if (clip !== null) {
				mixer = new AnimationMixer(model);
				mixer.clipAction(clip).play();
			}
			invalidate();
		});

		return () => {
			cancelled = true;
			mixer?.stopAllAction();
			model?.removeFromParent();
			mixer = null;
			model = null;
		};
	});

	useTask((delta) => {
		if (!root || !pivot) return;
		const pose = entityPose(entity);
		root.position.set(pose.position[0], pose.position[1], pose.position[2]);
		pivot.rotation.set(pose.rotation[0], pose.rotation[1], pose.rotation[2]);
		mixer?.update(delta);
	});
</script>

<T.Group bind:ref={root}>
	<T.Group bind:ref={pivot} />
</T.Group>
