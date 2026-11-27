<!-- One live entity drawn by a mod fragment shader. The quad is camera-facing.
     `face` samples the server-resolved `visual.shader.face` sprite, or a 1x1
     white texture while it loads or when none is declared; `uv` is the quad
     UV. A failed fetch or unverified source draws nothing. -->
<script lang="ts">
	import { T, useTask, useThrelte } from "@threlte/core";
	import { Billboard } from "@threlte/extras";
	import { onDestroy } from "svelte";
	import {
		DataTexture,
		DoubleSide,
		Group,
		RGBAFormat,
		ShaderMaterial,
		Vector4,
		type Texture
	} from "three";
	import {
		assembleFragmentShader,
		SHADER_VERTEX,
		shaderFailed
	} from "$components/game/fx/modShader";
	import {
		createUniformBlock,
		setParams,
		updateUniformBlock,
		type UniformBlock
	} from "$components/game/fx/uniformAbi";
	import { assetShaders, type ShaderLease } from "./assetShaders";
	import { assetTextures, contentHashFromUrl } from "./assetTextures";
	import { entityShaderFrame, integrateTravel } from "./entityShader";
	import { entityPose, type EntityVisual } from "../entity/entityVisual";
	import type { Entity, Vec3 } from "../entity/registry";

	let {
		entity,
		visual
	}: {
		entity: Entity;
		visual: Extract<EntityVisual, { kind: "shader" }>;
	} = $props();

	const { invalidate } = useThrelte();

	const white = new DataTexture(new Uint8Array([255, 255, 255, 255]), 1, 1, RGBAFormat);
	white.needsUpdate = true;

	function faceTexture(): Texture | null {
		const face = visual.face;
		if (face === undefined) return null;
		try {
			return assetTextures.getImage(
				face.hash ?? contentHashFromUrl(face.url) ?? face.url,
				face.url
			);
		} catch {
			return null;
		}
	}

	// INFO: the cache owns the shared texture; this component never disposes
	//       it. Read once: a changed `visual` is ignored, and a failed load
	//       keeps the white face for the entity's life.
	const face = faceTexture();
	const travel: Vec3 = [0, 0, 0];

	let material: ShaderMaterial | undefined = $state();
	let root = $state<Group>();
	let inner = $state<Group>();
	let lease: ShaderLease | null = null;
	let shaderTime = 0;
	let shaderAge = 0;

	$effect(() => {
		let cancelled = false;
		const hash = visual.hash ?? visual.url;
		if (shaderFailed(hash)) return;
		void assetShaders.acquire(visual.url, visual.hash).then((acquired) => {
			if (cancelled || acquired === null) return;
			lease = acquired;
			const uniforms = {
				...createUniformBlock(),
				uFace: { value: white as Texture },
				uFaceRect: { value: new Vector4(0, 0, 1, 1) },
				uTurned: { value: 0 }
			};
			setParams(uniforms, visual.params);
			const built = new ShaderMaterial({
				vertexShader: SHADER_VERTEX,
				fragmentShader: assembleFragmentShader(acquired.source),
				uniforms,
				transparent: true,
				depthWrite: false,
				toneMapped: false,
				side: DoubleSide
			});
			built.customProgramCacheKey = () => `EntityModShader_${visual.hash ?? visual.url}`;
			material = built;
			invalidate();
		});
		return () => {
			cancelled = true;
		};
	});

	onDestroy(() => {
		material?.dispose();
		material = undefined;
		lease?.release();
		lease = null;
		white.dispose();
	});

	useTask((delta) => {
		if (root !== undefined && inner !== undefined) {
			const pose = entityPose(entity);
			root.position.set(pose.position[0], pose.position[1], pose.position[2]);
			root.scale.setScalar(pose.scale);
			inner.rotation.set(pose.rotation[0], pose.rotation[1], pose.rotation[2]);
		}
		const active = material;
		if (active === undefined) return;
		shaderTime += delta;
		shaderAge += delta;
		const frame = entityShaderFrame(entity, {
			time: shaderTime,
			age: shaderAge,
			delta
		});
		integrateTravel(travel, frame.uVelocity ?? [0, 0, 0], delta);
		const block = active.uniforms as unknown as UniformBlock;
		updateUniformBlock(block, frame);
		block.uTravel.value = travel;
		const faceUniform = active.uniforms.uFace;
		if (face !== null && face.image != null && faceUniform.value !== face) {
			faceUniform.value = face;
		}
		invalidate();
	});
</script>

<T.Group bind:ref={root}>
	<Billboard>
		<T.Group bind:ref={inner}>
			{#if material}
				<T.Mesh {material}>
					<T.PlaneGeometry args={[visual.size, visual.size]} />
				</T.Mesh>
			{/if}
		</T.Group>
	</Billboard>
</T.Group>
