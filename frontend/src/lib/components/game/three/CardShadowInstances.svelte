<!-- One instanced batch for every live card shadow. A shadow used to be its own
     mesh inside each card's group, so every card cost a draw; the instances
     here carry the exact matrix that mesh would have had, and the batch order
     reproduces three's transparent sort so blending rounds the same way.
     Shadows stay out of the card tree, so they are never a raycast target. -->
<script module lang="ts">
	import type { WebGLProgramParametersWithUniforms } from "three";

	export const SHADOW_PROGRAM_KEY = "CardShadowInstances_InstanceAlpha";

	/** The shared shadow material carries the per-instance fade in one
	 *  instanced attribute instead of one vertex colour per card. */
	export function patchShadowShader(shader: WebGLProgramParametersWithUniforms) {
		shader.vertexShader =
			"attribute float aShadowAlpha;\nvarying float vShadowAlpha;\n" + shader.vertexShader;
		shader.vertexShader = shader.vertexShader.replace(
			"#include <begin_vertex>",
			"#include <begin_vertex>\n\tvShadowAlpha = aShadowAlpha;"
		);
		shader.fragmentShader = "varying float vShadowAlpha;\n" + shader.fragmentShader;
		shader.fragmentShader = shader.fragmentShader.replace(
			"#include <color_fragment>",
			"#include <color_fragment>\n\tdiffuseColor.a *= vShadowAlpha;"
		);
	}
</script>

<script lang="ts">
	import { T, useTask, type CurrentWritable } from "@threlte/core";
	import { onDestroy } from "svelte";
	import {
		Color,
		DynamicDrawUsage,
		Group,
		InstancedBufferAttribute,
		InstancedMesh,
		Matrix4,
		Object3D,
		PlaneGeometry,
		Vector3,
		type Camera,
		type MeshBasicMaterial,
		type Texture
	} from "three";
	import { useCardRegistry } from "../animation/cardRegistry.svelte";
	import { useCardBus } from "../card-bus.svelte";
	import { cardRenderOrder } from "./renderOrder";
	import {
		CARD_DRAG_SCALE,
		CARD_HEIGHT,
		CARD_HOVER_LIFT,
		CARD_HOVER_SCALE,
		CARD_WIDTH
	} from "./units";
	import { ensureCardAttributes, writeVertexColor } from "./cardPlaneAttributes";
	import {
		cardMaterialParts,
		getCardMaterial,
		releaseCardMaterial
	} from "./cardMaterialStore.svelte";
	import { loadSilhouette } from "./textures";
	import { freezeMatrix } from "./staticMatrix";

	// The fallback CardView3D hands a card whose owner published no shadow.
	const FLIGHT_SHADOW_OFFSET = 0.08;
	const FLIGHT_SHADOW_DROP_Z = 0.05;
	const FLIGHT_SHADOW_OPACITY = 0.35;
	// The drag perspective kick CardMesh3D applies to a lifted shadow.
	const DRAG_SHADOW_EXTRA = 0.12;
	const DRAG_SHADOW_SCALE = 0.15;

	interface ShadowSpec {
		texture: Texture;
		offsetX: number;
		dropZ: number;
		opacity: number;
		scale?: number;
	}

	interface ShadowItem {
		tier: number;
		texture: Texture;
		depthTest: boolean;
		matrix: Matrix4;
		alpha: number;
		z: number;
		order: number;
	}

	interface ShadowRun {
		tier: number;
		texture: Texture;
		depthTest: boolean;
		start: number;
		end: number;
	}

	interface Batch {
		mesh: InstancedMesh;
		alpha: InstancedBufferAttribute;
		capacity: number;
		used: boolean;
	}

	const BLACK = new Color(0, 0, 0);
	const CARD_DIMENSION = Math.max(CARD_WIDTH, CARD_HEIGHT) / 2;

	const registry = useCardRegistry();
	const bus = useCardBus();
	// The transparent sort key is the shadow's NDC depth, which only the active
	// camera can give. A harness without one falls back to registry order.
	let { camera }: { camera?: CurrentWritable<Camera> } = $props();

	let root = $state<Group>();
	let shadowTexture = $state<Texture | null>(null);

	$effect(() => {
		let cancelled = false;
		loadSilhouette("/assets/cards/background.png").then((texture) => {
			if (!cancelled) shadowTexture = texture;
		});
		return () => {
			cancelled = true;
		};
	});

	$effect(() => {
		if (root) freezeMatrix(root);
	});

	const scratchParent = new Object3D();
	const scratchMid = new Object3D();
	scratchMid.rotation.x = -Math.PI / 2;
	scratchMid.updateMatrix();
	const scratchShadow = new Object3D();
	const world = new Matrix4();
	const projScreen = new Matrix4();
	const worldPosition = new Vector3();

	const items: ShadowItem[] = [];
	const matrices: Matrix4[] = [];
	const runs: ShadowRun[] = [];
	const batches = new Map<string, Batch>();
	const materials = new Map<
		string,
		{ material: MeshBasicMaterial; depthTest: boolean; texture: Texture }
	>();
	const tierGroups = new Map<number, Group>();
	const runCounters = new Map<string, number>();

	/** The tier group is what gives a batch the same `groupOrder` the card's own
	 *  group had, so a shadow still sorts against other transparent objects
	 *  exactly where it did before. */
	function tierGroup(tier: number): Group {
		let group = tierGroups.get(tier);
		if (group === undefined) {
			group = new Group();
			group.renderOrder = tier;
			group.matrixAutoUpdate = false;
			group.updateMatrix();
			root?.add(group);
			tierGroups.set(tier, group);
		}
		return group;
	}

	function materialFor(texture: Texture, depthTest: boolean): MeshBasicMaterial {
		const key = `${texture.uuid}|${depthTest ? 1 : 0}`;
		const existing = materials.get(key);
		if (existing !== undefined) return existing.material;
		const material = getCardMaterial("shadow", cardMaterialParts.shadow(depthTest, texture), {
			map: texture,
			transparent: true,
			depthTest,
			depthWrite: false,
			patch: patchShadowShader,
			programKey: SHADOW_PROGRAM_KEY
		});
		materials.set(key, { material, depthTest, texture });
		return material;
	}

	function createBatch(
		tier: number,
		texture: Texture,
		depthTest: boolean,
		capacity: number
	): Batch {
		const geometry = new PlaneGeometry(CARD_WIDTH, CARD_HEIGHT);
		ensureCardAttributes(geometry);
		writeVertexColor(geometry, BLACK, 1);
		const alpha = new InstancedBufferAttribute(new Float32Array(capacity), 1);
		alpha.setUsage(DynamicDrawUsage);
		geometry.setAttribute("aShadowAlpha", alpha);
		const mesh = new InstancedMesh(geometry, materialFor(texture, depthTest), capacity);
		mesh.instanceMatrix.setUsage(DynamicDrawUsage);
		mesh.matrixAutoUpdate = false;
		mesh.updateMatrix();
		// The batch's own origin says nothing about where its instances land, so
		// a frustum test against it would cull visible shadows.
		mesh.frustumCulled = false;
		mesh.count = 0;
		mesh.visible = false;
		tierGroup(tier).add(mesh);
		return { mesh, alpha, capacity, used: false };
	}

	function disposeBatch(batch: Batch): void {
		batch.mesh.parent?.remove(batch.mesh);
		batch.mesh.geometry.dispose();
		batch.mesh.dispose();
	}

	function nextCapacity(count: number): number {
		let capacity = 16;
		while (capacity < count) capacity *= 2;
		return capacity;
	}

	/** Writes an instance matrix only when its float32 image changed, so an
	 *  unchanged board uploads nothing. */
	function writeInstanceMatrix(batch: Batch, index: number, matrix: Matrix4): boolean {
		const array = batch.mesh.instanceMatrix.array as Float32Array;
		const offset = index * 16;
		const elements = matrix.elements;
		for (let i = 0; i < 16; i += 1) {
			if (array[offset + i] !== Math.fround(elements[i])) {
				batch.mesh.setMatrixAt(index, matrix);
				return true;
			}
		}
		return false;
	}

	function writeInstanceAlpha(batch: Batch, index: number, alpha: number): boolean {
		const array = batch.alpha.array as Float32Array;
		const stored = Math.fround(alpha);
		if (array[index] === stored) return false;
		array[index] = stored;
		return true;
	}

	useTask(() => {
		if (!root) return;
		const texture = shadowTexture;
		const fallback: ShadowSpec | null =
			texture === null
				? null
				: {
						texture,
						offsetX: FLIGHT_SHADOW_OFFSET,
						dropZ: FLIGHT_SHADOW_DROP_Z,
						opacity: FLIGHT_SHADOW_OPACITY
					};

		const current = camera?.current;
		if (current !== undefined) {
			current.updateMatrixWorld();
			projScreen.multiplyMatrices(current.projectionMatrix, current.matrixWorldInverse);
		}

		items.length = 0;
		matrices.length = 0;
		const pendingPlayId = bus?.pendingLocalPlayDrawnId ?? null;
		let order = 0;
		for (const handle of registry.activeFlights) {
			order += 1;
			const pose = handle.pose;
			const decoration = handle.decoration;
			const shadow = (decoration?.shadow as ShadowSpec | undefined) ?? fallback;
			if (shadow === null) continue;
			const opacity = decoration?.opacity ?? pose.opacity;
			const dragT = pose.dragT ?? 0;
			const alpha = shadow.opacity * (1 + 0.2 * dragT) * opacity;
			if (!(alpha > 0)) continue;

			const liftT = pose.liftT ?? 0;
			const hovered = Boolean(decoration?.hovered);
			const hoverPush = decoration?.hoverPush ?? [0, 0];
			const pushX = pose.pushX ?? 0;
			const spinDeg = pose.spinDeg + (decoration?.hoverSpinDeg ?? 0) + (pose.hoverSpinDeg ?? 0);
			const spinRad = (spinDeg * Math.PI) / 180;
			const flipRad = (pose.flipDeg * Math.PI) / 180;
			const animatedScale =
				pose.scale *
				(1 + (CARD_HOVER_SCALE - 1) * liftT * (1 - dragT) + (CARD_DRAG_SCALE - 1) * dragT);
			const flipLift = Math.abs(Math.sin(flipRad)) * CARD_DIMENSION * animatedScale;
			const shadowExtraOffset = DRAG_SHADOW_EXTRA * dragT;
			const shadowScale = (shadow.scale ?? 1) * (1 + DRAG_SHADOW_SCALE * dragT);

			scratchParent.position.set(
				pose.x + hoverPush[0] * liftT + pushX,
				pose.y + (hovered ? CARD_HOVER_LIFT * liftT : 0) + flipLift,
				pose.z + hoverPush[1] * liftT
			);
			scratchParent.scale.setScalar(animatedScale);
			scratchParent.updateMatrix();

			scratchShadow.position.set(
				-shadow.offsetX - shadowExtraOffset / animatedScale,
				0,
				(-shadow.dropZ - shadowExtraOffset - flipLift) / animatedScale
			);
			scratchShadow.rotation.z = spinRad;
			scratchShadow.scale.setScalar(shadowScale);
			scratchShadow.updateMatrix();

			const matrix = matrices[items.length] ?? new Matrix4();
			matrices[items.length] = matrix;
			world
				.multiplyMatrices(scratchParent.matrix, scratchMid.matrix)
				.multiply(scratchShadow.matrix);
			matrix.copy(world);

			const holdLifted = pendingPlayId !== null && handle.id === String(pendingPlayId);
			const depthTest = !(dragT > 0) && !holdLifted;
			worldPosition.setFromMatrixPosition(matrix);
			if (current !== undefined) worldPosition.applyMatrix4(projScreen);

			items.push({
				tier: cardRenderOrder({ liftT, dragT }, holdLifted),
				texture: shadow.texture,
				depthTest,
				matrix,
				alpha,
				z: worldPosition.z,
				order
			});
		}

		// three draws transparent objects by groupOrder, then renderOrder, then
		// farthest z first, then object id. The batch keeps the tiers and the
		// per-tier position of each run, so only this order is left to reproduce.
		items.sort((a, b) => a.tier - b.tier || b.z - a.z || a.order - b.order);

		runs.length = 0;
		for (let i = 0; i < items.length; i += 1) {
			const item = items[i];
			const previous = runs[runs.length - 1];
			if (
				previous === undefined ||
				previous.tier !== item.tier ||
				previous.texture !== item.texture ||
				previous.depthTest !== item.depthTest
			) {
				runs.push({
					tier: item.tier,
					texture: item.texture,
					depthTest: item.depthTest,
					start: i,
					end: i + 1
				});
			} else {
				previous.end = i + 1;
			}
		}

		runCounters.clear();
		for (const batch of batches.values()) batch.used = false;

		let previousTier = Number.NaN;
		let tierIndex = 0;
		for (const run of runs) {
			if (run.tier !== previousTier) {
				previousTier = run.tier;
				tierIndex = 0;
			}
			const variantKey = `${run.tier}|${run.texture.uuid}|${run.depthTest ? 1 : 0}`;
			const runIndex = runCounters.get(variantKey) ?? 0;
			runCounters.set(variantKey, runIndex + 1);
			const runKey = `${variantKey}|${runIndex}`;
			const count = run.end - run.start;

			let batch = batches.get(runKey);
			if (batch !== undefined && batch.capacity < count) {
				disposeBatch(batch);
				batches.delete(runKey);
				batch = undefined;
			}
			if (batch === undefined) {
				batch = createBatch(run.tier, run.texture, run.depthTest, nextCapacity(count));
				batches.set(runKey, batch);
			}
			batch.used = true;
			batch.mesh.visible = true;
			// Within one tier the shadows are the only transparent objects at
			// this renderOrder, so the run index can order the batches without
			// moving any of them across a tier.
			batch.mesh.renderOrder = run.tier - 1 + tierIndex * 1e-4;
			tierIndex += 1;

			let matrixChanged = false;
			let alphaChanged = false;
			for (let i = run.start; i < run.end; i += 1) {
				const item = items[i];
				const index = i - run.start;
				if (writeInstanceMatrix(batch, index, item.matrix)) matrixChanged = true;
				if (writeInstanceAlpha(batch, index, item.alpha)) alphaChanged = true;
			}
			batch.mesh.count = count;
			if (matrixChanged) batch.mesh.instanceMatrix.needsUpdate = true;
			if (alphaChanged) batch.alpha.needsUpdate = true;
		}

		for (const batch of batches.values()) {
			if (!batch.used) batch.mesh.visible = false;
		}
	});

	onDestroy(() => {
		for (const batch of batches.values()) disposeBatch(batch);
		batches.clear();
		for (const group of tierGroups.values()) group.parent?.remove(group);
		tierGroups.clear();
		for (const { material, depthTest, texture } of materials.values()) {
			releaseCardMaterial("shadow", cardMaterialParts.shadow(depthTest, texture));
		}
		materials.clear();
	});
</script>

<T.Group bind:ref={root} />
