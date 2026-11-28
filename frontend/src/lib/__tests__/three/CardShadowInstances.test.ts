// CardShadowInstances' Threlte surface is the real-three stand-in, so the
// tests mount it into a real Scene and read the InstancedMesh batches it
// builds. No GL context is needed: the material store holds plain three
// objects and the task callback is driven by hand.
// Pinned: one batch per render tier and silhouette, the exact matrix the old
// per-card shadow mesh composed, exclusion of unshadowed and invisible cards,
// and the teardown that frees geometry, mesh and material lease.

import { describe, it, expect, vi, afterEach } from "vitest";
import type { Component } from "svelte";
import {
	Group,
	InstancedMesh,
	Matrix4,
	Mesh,
	Object3D,
	Quaternion,
	Scene,
	Texture,
	Vector3
} from "three";
import RealThree from "./RealThree.svelte";
import { PARENT_KEY, clearTasks, registerTask, runTasks, setRealName } from "./realThree";

vi.mock("@threlte/core", () => {
	const cache = new Map<string | symbol, Component>();
	return {
		T: new Proxy(
			{},
			{
				get: (_target, name) => {
					let wrapped = cache.get(name);
					if (!wrapped) {
						wrapped = ((anchor: unknown, props: unknown) => {
							setRealName(String(name));
							return (RealThree as unknown as (a: unknown, p: unknown) => unknown)(anchor, props);
						}) as unknown as Component;
						cache.set(name, wrapped);
					}
					return wrapped;
				}
			}
		),
		useTask: (task: (delta: number) => void) => registerTask(task)
	};
});

// The silhouette effect never settles, so no card gets the fallback shadow:
// every shadow in these tests is the decoration the test published.
vi.mock("$components/game/three/textures", () => ({
	loadSilhouette: vi.fn(() => new Promise<Texture>(() => {})),
	loadTexture: vi.fn(() => new Promise<Texture>(() => {}))
}));

import { render, cleanup } from "@testing-library/svelte";
import { flushSync, tick } from "svelte";
import CardShadowInstances from "$components/game/three/CardShadowInstances.svelte";
import {
	CardRegistry,
	CARD_REGISTRY_KEY,
	type CardDecoration
} from "$components/game/animation/cardRegistry.svelte";
import { CardBus, CARD_BUS_KEY } from "$components/game/card-bus.svelte";
import { createDefaultFlightPose, type FlightPose } from "$components/game/animation/renderContext";
import {
	CARD_DRAG_SCALE,
	CARD_HEIGHT,
	CARD_HOVER_SCALE,
	CARD_WIDTH
} from "$components/game/three/units";
import {
	cardMaterialParts,
	cardMaterialRefCount
} from "$components/game/three/cardMaterialStore.svelte";
import { RENDER_ORDER } from "$components/game/three/renderOrder";

const DRAG_SHADOW_EXTRA = 0.12;
const DRAG_SHADOW_SCALE = 0.15;
const CARD_DIMENSION = Math.max(CARD_WIDTH, CARD_HEIGHT) / 2;

interface ShadowSpec {
	texture: Texture;
	offsetX: number;
	dropZ: number;
	opacity: number;
	scale?: number;
}

function makeShadow(texture: Texture, overrides: Partial<ShadowSpec> = {}): ShadowSpec {
	return { texture, offsetX: 0.08, dropZ: 0.05, opacity: 0.4, ...overrides };
}

/** The transform the removed per-card shadow mesh carried: card group at the
 *  pose, a mid group rotated flat, then the shadow at its offset in the
 *  shadow group's own world-aligned space. */
function oldShadowMatrix(pose: FlightPose, spec: ShadowSpec): Matrix4 {
	const dragT = pose.dragT ?? 0;
	const liftT = pose.liftT ?? 0;
	const animatedScale =
		pose.scale * (1 + (CARD_HOVER_SCALE - 1) * liftT * (1 - dragT) + (CARD_DRAG_SCALE - 1) * dragT);
	const flipRad = (pose.flipDeg * Math.PI) / 180;
	const flipLift = Math.abs(Math.sin(flipRad)) * CARD_DIMENSION * animatedScale;
	const extra = DRAG_SHADOW_EXTRA * dragT;
	const shadowScale = (spec.scale ?? 1) * (1 + DRAG_SHADOW_SCALE * dragT);

	const card = new Object3D();
	card.position.set(pose.x, pose.y + flipLift, pose.z);
	card.scale.setScalar(animatedScale);
	card.updateMatrix();

	const mid = new Object3D();
	mid.rotation.x = -Math.PI / 2;
	mid.updateMatrix();

	const shadow = new Object3D();
	shadow.position.set(
		-spec.offsetX - extra / animatedScale,
		0,
		(-spec.dropZ - extra - flipLift) / animatedScale
	);
	shadow.rotation.z = (pose.spinDeg * Math.PI) / 180;
	shadow.scale.setScalar(shadowScale);
	shadow.updateMatrix();

	return new Matrix4().multiplyMatrices(card.matrix, mid.matrix).multiply(shadow.matrix);
}

function addCard(
	registry: CardRegistry,
	id: string,
	pose: Partial<FlightPose>,
	decoration?: CardDecoration
): FlightPose {
	const handlePose = registry.ensureEntry(id, createDefaultFlightPose(pose), {
		type: "blue",
		value: "4",
		members: {},
		properties: {}
	});
	if (decoration !== undefined) registry.setDecoration(id, decoration);
	return handlePose;
}

async function settle(): Promise<void> {
	for (let i = 0; i < 6; i++) {
		await tick();
		flushSync();
	}
}

async function mountShadowInstances(registry: CardRegistry): Promise<Scene> {
	const scene = new Scene();
	const bus = new CardBus();
	render(CardShadowInstances, {
		context: new Map<unknown, unknown>([
			[PARENT_KEY, scene],
			[CARD_REGISTRY_KEY, registry],
			[CARD_BUS_KEY, bus]
		])
	});
	await settle();
	runTasks();
	return scene;
}

function shadowMeshes(scene: Scene): InstancedMesh[] {
	const meshes: InstancedMesh[] = [];
	scene.traverse((object) => {
		if ((object as InstancedMesh).isInstancedMesh) meshes.push(object as InstancedMesh);
	});
	return meshes;
}

function instanceMatrix(mesh: InstancedMesh, index: number): Matrix4 {
	return new Matrix4().fromArray(mesh.instanceMatrix.array as Float32Array, index * 16);
}

function expectMatrix(actual: Matrix4, expected: Matrix4): void {
	for (let i = 0; i < 16; i++) expect(actual.elements[i]).toBeCloseTo(expected.elements[i], 5);
}

/** Three resets `groupOrder` at every Group to that Group's `renderOrder`, and
 *  an object sorts by the last one over it. */
function groupOrderOf(object: Object3D): number {
	let groupOrder = 0;
	for (let node = object.parent; node !== null; node = node.parent) {
		if ((node as Group).isGroup) groupOrder = node.renderOrder;
	}
	return groupOrder;
}

function sortedByRenderOrder(objects: Object3D[]): Object3D[] {
	return [...objects].sort(
		(a, b) => groupOrderOf(a) - groupOrderOf(b) || a.renderOrder - b.renderOrder || a.id - b.id
	);
}

function decomposedScale(matrix: Matrix4): Vector3 {
	const scale = new Vector3();
	matrix.decompose(new Vector3(), new Quaternion(), scale);
	return scale;
}

/** Length of the first linear column: zero for a collapsed instance, whatever
 *  the quaternion extraction does with a degenerate matrix. */
function linearScale(matrix: Matrix4): number {
	const elements = matrix.elements;
	return Math.hypot(elements[0], elements[1], elements[2]);
}

describe("CardShadowInstances", () => {
	afterEach(() => {
		cleanup();
		clearTasks();
	});

	it("batches one silhouette in one tier with the old per-card matrices", async () => {
		const texture = new Texture();
		const registry = new CardRegistry();
		const firstPose = addCard(
			registry,
			"1",
			{ x: -0.5, y: 0.2, z: 0 },
			{ opacity: 1, shadow: makeShadow(texture) }
		);
		const secondPose = addCard(
			registry,
			"2",
			{ x: 0.5, y: 0.2, z: 0 },
			{ opacity: 1, shadow: makeShadow(texture) }
		);

		const scene = await mountShadowInstances(registry);
		const meshes = shadowMeshes(scene);

		expect(meshes).toHaveLength(1);
		expect(meshes[0].count).toBe(2);
		expectMatrix(instanceMatrix(meshes[0], 0), oldShadowMatrix(firstPose, makeShadow(texture)));
		expectMatrix(instanceMatrix(meshes[0], 1), oldShadowMatrix(secondPose, makeShadow(texture)));

		// The old mesh nested the offset in world-aligned space: position offset
		// and drop stay fixed, and the silhouette keeps the card's scale.
		const first = instanceMatrix(meshes[0], 0);
		const position = new Vector3().setFromMatrixPosition(first);
		expect(position.x).toBeCloseTo(firstPose.x - 0.08);
		expect(position.y).toBeCloseTo(firstPose.y - 0.05);
		expect(position.z).toBeCloseTo(firstPose.z);
		expect(decomposedScale(first).x).toBeCloseTo(1);
	});

	it("builds one batch per render-order tier, in registry order within a tier", async () => {
		const texture = new Texture();
		const registry = new CardRegistry();
		const restingPose = addCard(
			registry,
			"resting",
			{ x: -0.5, y: 0.2, z: 0 },
			{ opacity: 1, shadow: makeShadow(texture) }
		);
		const liftedPose = addCard(
			registry,
			"lifted",
			{ x: 0.5, y: 0.2, z: 0, liftT: 1 },
			{ opacity: 1, shadow: makeShadow(texture) }
		);

		const scene = await mountShadowInstances(registry);
		const meshes = shadowMeshes(scene);

		expect(meshes).toHaveLength(2);
		expect(meshes.map((mesh) => mesh.count)).toEqual([1, 1]);
		expect(meshes[0].parent?.renderOrder).toBe(0);
		expect(meshes[1].parent?.renderOrder).toBe(0);
		expect(meshes[0].renderOrder).toBe(RENDER_ORDER.idle - 1);
		expect(meshes[1].renderOrder).toBe(RENDER_ORDER.lifted - 1);

		expectMatrix(instanceMatrix(meshes[0], 0), oldShadowMatrix(restingPose, makeShadow(texture)));
		expectMatrix(instanceMatrix(meshes[1], 0), oldShadowMatrix(liftedPose, makeShadow(texture)));
	});

	it("sorts a dragged card's shadow before the transparent face", async () => {
		const texture = new Texture();
		const registry = new CardRegistry();
		addCard(
			registry,
			"dragged",
			{ x: 0, y: 0.2, z: 0, dragT: 1 },
			{ opacity: 1, shadow: makeShadow(texture) }
		);

		const scene = await mountShadowInstances(registry);
		const shadow = shadowMeshes(scene)[0];
		expect(shadow.renderOrder).toBe(RENDER_ORDER.dragged - 1);
		expect(groupOrderOf(shadow)).toBe(0);

		// A face under a group with renderOrder 0, as CardMesh3D's rotation
		// group leaves it.
		const faceGroup = new Group();
		const face = new Mesh();
		face.renderOrder = RENDER_ORDER.dragged;
		faceGroup.add(face);

		expect(sortedByRenderOrder([face, shadow])[0]).toBe(shadow);
	});

	it("leaves a card without shadow decoration out of every batch", async () => {
		const texture = new Texture();
		const registry = new CardRegistry();
		const shadowedPose = addCard(
			registry,
			"shadowed",
			{ x: -0.5, y: 0.2, z: 0 },
			{ opacity: 1, shadow: makeShadow(texture) }
		);
		addCard(registry, "bare", { x: 0.5, y: 0.2, z: 0 });

		const scene = await mountShadowInstances(registry);
		const meshes = shadowMeshes(scene);

		expect(meshes).toHaveLength(1);
		expect(meshes[0].count).toBe(1);
		expectMatrix(instanceMatrix(meshes[0], 0), oldShadowMatrix(shadowedPose, makeShadow(texture)));
	});

	it("writes no visible instance for a hidden or zero-scale card", async () => {
		const texture = new Texture();
		const registry = new CardRegistry();
		addCard(
			registry,
			"hidden",
			{ x: -0.5, y: 0.2, z: 0 },
			{
				opacity: 0,
				shadow: makeShadow(texture)
			}
		);
		addCard(
			registry,
			"collapsed",
			{ x: 0.5, y: 0.2, z: 0, scale: 0 },
			{
				opacity: 1,
				shadow: makeShadow(texture)
			}
		);

		const scene = await mountShadowInstances(registry);
		const matrices = shadowMeshes(scene).flatMap((mesh) =>
			Array.from({ length: mesh.count }, (_unused, index) => instanceMatrix(mesh, index))
		);

		// The hidden card never becomes an item; a zero-scale card can still be
		// written, but its instance has no positive scale to show.
		expect(matrices).toHaveLength(1);
		for (const matrix of matrices) {
			expect(Number.isFinite(linearScale(matrix)) && linearScale(matrix) > 0).toBe(false);
		}
	});

	it("disposes its geometry and mesh and releases the material on destroy", async () => {
		const texture = new Texture();
		const registry = new CardRegistry();
		addCard(
			registry,
			"1",
			{ x: 0, y: 0, z: 0 },
			{
				opacity: 1,
				shadow: makeShadow(texture)
			}
		);

		const scene = await mountShadowInstances(registry);
		const meshes = shadowMeshes(scene);
		expect(meshes).toHaveLength(1);
		const parts = cardMaterialParts.shadow(true, texture);
		expect(cardMaterialRefCount("shadow", parts)).toBe(1);

		const geometryDispose = vi.spyOn(meshes[0].geometry, "dispose");
		const meshDispose = vi.spyOn(meshes[0], "dispose");

		cleanup();

		expect(geometryDispose).toHaveBeenCalledTimes(1);
		expect(meshDispose).toHaveBeenCalledTimes(1);
		expect(shadowMeshes(scene)).toHaveLength(0);
		expect(scene.children).toHaveLength(0);
		expect(cardMaterialRefCount("shadow", parts)).toBe(0);
	});
});
