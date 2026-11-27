<!-- One instanced quad pool for every particle burst in the scene.

     The CPU pool (particlePool.ts) owns the simulation: `useTask` advances it
     by the frame delta and copies its slots into the instanced attributes;
     the vertex shader only billboards the shared quad and fades each instance
     over its normalized life. Colour and size over life are blended here on
     the CPU; the material blends premultiplied, so one draw mixes covering
     and additive particles. Geometry and material are built once and the
     attributes mutated in place, so the compiled GPU program never changes.

     Mounted by Scene3D as a sibling of AllCards3D, outside the rotating board
     group: bursts are placed in world space (the step renderer resolves its
     target through RenderContext, which already folds the board's yaw). This
     component itself does not gate on storeRenderSettings.particlesActive; the
     gate lives at the mount site, so the per-frame work here is only paid while
     particles are wanted.
     It registers with storeParticles as the burst sink; with no field mounted
     spawn/clear are no-ops. -->
<script lang="ts">
	import { onDestroy } from "svelte";
	import { T, useTask, useThrelte } from "@threlte/core";
	import * as THREE from "three";
	import { storeFxBudget } from "$stores/fxBudget.svelte";
	import type { ParticleEmitter } from "./particleEmitter";
	import { ParticlePool, type ParticleOrigin } from "./particlePool";
	import { storeParticles, type ParticleSink } from "./particles.svelte";
	import { buildParticleFragmentShader, buildParticleVertexShader } from "./particleShader";

	// A single flat quad, ±0.5 in its own local X/Y — particle.vert.glsl scales
	// and billboards it per instance, so this never changes.
	const QUAD_POSITIONS = new Float32Array([-0.5, -0.5, 0, 0.5, -0.5, 0, 0.5, 0.5, 0, -0.5, 0.5, 0]);
	const QUAD_INDICES = new Uint16Array([0, 1, 2, 0, 2, 3]);

	// A larger delta is a buried/backgrounded frame, not motion: advancing a
	// burst by it would teleport it across the board. Resume with a short step.
	const MAX_FRAME_SECONDS = 0.1;

	// Snapshotted at mount, like AmbientDust3D's device-tier count. Task 4
	// mounts the field only while the budget is non-zero and re-mounts follow
	// the gate, so a mid-match budget change takes effect on the next mount.
	const capacity = Math.max(0, Math.floor(storeFxBudget.maxParticles));
	const pool = new ParticlePool(capacity);

	const positionValues = new Float32Array(capacity * 3);
	const colorValues = new Float32Array(capacity * 3);
	const sizeValues = new Float32Array(capacity);
	const progressValues = new Float32Array(capacity);
	const velocityValues = new Float32Array(capacity * 3);
	const styleValues = new Float32Array(capacity * 2);

	// One dynamic instanced attribute per per-instance input the shader reads.
	// Dead slots are written as size 0 / progress 1, which collapses them to a
	// zero-area quad, so a fixed instance count avoids resizing the draw.
	const positionAttribute = new THREE.InstancedBufferAttribute(positionValues, 3);
	const colorAttribute = new THREE.InstancedBufferAttribute(colorValues, 3);
	const sizeAttribute = new THREE.InstancedBufferAttribute(sizeValues, 1);
	const progressAttribute = new THREE.InstancedBufferAttribute(progressValues, 1);
	const velocityAttribute = new THREE.InstancedBufferAttribute(velocityValues, 3);
	const styleAttribute = new THREE.InstancedBufferAttribute(styleValues, 2);
	const instancedAttributes = [
		positionAttribute,
		colorAttribute,
		sizeAttribute,
		progressAttribute,
		velocityAttribute,
		styleAttribute
	];
	for (const attribute of instancedAttributes) attribute.setUsage(THREE.DynamicDrawUsage);

	const geometry = new THREE.BufferGeometry();
	geometry.setAttribute("position", new THREE.BufferAttribute(QUAD_POSITIONS, 3));
	geometry.setIndex(new THREE.BufferAttribute(QUAD_INDICES, 1));
	geometry.setAttribute("aPosition", positionAttribute);
	geometry.setAttribute("aColor", colorAttribute);
	geometry.setAttribute("aSize", sizeAttribute);
	geometry.setAttribute("aProgress", progressAttribute);
	geometry.setAttribute("aVelocity", velocityAttribute);
	geometry.setAttribute("aStyle", styleAttribute);

	const material = new THREE.ShaderMaterial({
		vertexShader: buildParticleVertexShader(),
		fragmentShader: buildParticleFragmentShader(),
		transparent: true,
		depthWrite: false,
		toneMapped: false,
		blending: THREE.CustomBlending,
		blendEquation: THREE.AddEquation,
		blendSrc: THREE.OneFactor,
		blendDst: THREE.OneMinusSrcAlphaFactor,
		blendSrcAlpha: THREE.OneFactor,
		blendDstAlpha: THREE.OneMinusSrcAlphaFactor
	});

	const { invalidate } = useThrelte();

	function writeInstances(): void {
		for (let index = 0; index < capacity; index++) {
			const particle = pool.slots[index];
			const offset = index * 3;

			if (!particle.active) {
				sizeValues[index] = 0;
				progressValues[index] = 1;
				continue;
			}

			const progress = particle.life > 0 ? particle.age / particle.life : 1;
			positionValues[offset] = particle.x;
			positionValues[offset + 1] = particle.y;
			positionValues[offset + 2] = particle.z;
			colorValues[offset] = particle.r + (particle.r1 - particle.r) * progress;
			colorValues[offset + 1] = particle.g + (particle.g1 - particle.g) * progress;
			colorValues[offset + 2] = particle.b + (particle.b1 - particle.b) * progress;
			sizeValues[index] = particle.size * (1 + (particle.grow - 1) * progress);
			progressValues[index] = progress;
			velocityValues[offset] = particle.vx;
			velocityValues[offset + 1] = particle.vy;
			velocityValues[offset + 2] = particle.vz;
			styleValues[index * 2] = particle.shape;
			styleValues[index * 2 + 1] = particle.additive;
		}

		for (const attribute of instancedAttributes) attribute.needsUpdate = true;
	}

	// Registered synchronously at mount so a burst spawned right after the
	// scene boots is not dropped; onDestroy unregisters before disposing.
	const sink: ParticleSink = {
		spawn(def: ParticleEmitter, origin: ParticleOrigin): void {
			pool.spawn(def, origin);
			writeInstances();
			invalidate();
		},
		clear(): void {
			pool.clear();
			writeInstances();
			invalidate();
		}
	};
	const unregister = storeParticles.register(sink);

	let wasAlive = false;

	useTask(
		(delta) => {
			const step = Number.isFinite(delta) ? Math.min(Math.max(delta, 0), MAX_FRAME_SECONDS) : 0;
			pool.tick(step);

			const alive = pool.liveCount > 0;
			// Write on the last frame that retires a particle too, so the final
			// dead positions are uploaded; only then can the loop go idle.
			if (alive || wasAlive) {
				writeInstances();
				invalidate();
			}
			wasAlive = alive;
		},
		{ autoInvalidate: false }
	);

	onDestroy(() => {
		unregister();
		pool.clear();
		geometry.dispose();
		material.dispose();
	});
</script>

{#if capacity > 0}
	<!-- The pool moves instances far outside any bounding volume derived from
	     the shared quad, and three's frustum test cannot see attribute-driven
	     displacement; disabling it costs one draw of at most `capacity` quads. -->
	<T.InstancedMesh args={[geometry, material, capacity]} frustumCulled={false} dispose={false} />
{/if}
