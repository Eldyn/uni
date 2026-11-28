import { describe, it, expect, vi, afterEach } from "vitest";
import type { Component } from "svelte";
import { Object3D, Scene, Texture, Vector3 } from "three";
import RealThree from "./RealThree.svelte";
import CardsSceneRoot from "./CardsSceneRoot.svelte";
import {
	setRealName,
	registerTask,
	clearTasks,
	runTasks,
	measureMatrixWork,
	staleMatrixCount,
	freezeTree
} from "./realThree";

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

vi.mock("$components/game/three/textures", () => ({
	loadTexture: vi.fn(() => Promise.resolve(new Texture())),
	loadSilhouette: vi.fn(() => Promise.resolve(new Texture()))
}));

import { render, cleanup } from "@testing-library/svelte";
import { flushSync, tick } from "svelte";
import { CardRegistry, CARD_REGISTRY_KEY } from "$components/game/animation/cardRegistry.svelte";
import { createDefaultFlightPose, type FlightPose } from "$components/game/animation/renderContext";
import { storeTableSpin } from "$stores/tableSpin.svelte";

const HAND_CARDS = 10;
const DISCARD_CARDS = 30;
const SEATS = 3;
const CARDS_PER_SEAT = 10;
const BOARD_CARDS = HAND_CARDS + DISCARD_CARDS + SEATS * CARDS_PER_SEAT;
const DISCARD_TOP_INDEX = HAND_CARDS + DISCARD_CARDS - 1;

async function settle(): Promise<void> {
	for (let i = 0; i < 6; i++) {
		await tick();
		flushSync();
	}
}

function seedBoard(registry: CardRegistry): FlightPose[] {
	const poses: FlightPose[] = [];
	const add = (x: number, y: number, z: number, spinDeg = 0) => {
		const id = String(poses.length + 1);
		const meta = { type: "blue", value: "4", members: {}, properties: {} };
		poses.push(registry.ensureEntry(id, createDefaultFlightPose({ x, y, z, spinDeg }), meta));
		registry.setDecoration(id, { opacity: 1 });
	};
	for (let i = 0; i < HAND_CARDS; i++) add(-3 + i * 0.7, 0.2 + i * 0.01, 4);
	for (let i = 0; i < DISCARD_CARDS; i++) add(0.02 * i, 0.02 * i, 0.01 * i, i * 11);
	for (let seat = 0; seat < SEATS; seat++)
		for (let i = 0; i < CARDS_PER_SEAT; i++) add(-4 + seat * 4 + i * 0.2, 0.1, -3, 180);
	return poses;
}

describe("card matrices", () => {
	afterEach(() => {
		cleanup();
		clearTasks();
	});

	async function mountBoard() {
		const scene = new Scene();
		// INFO: Scene3D freezes the scene root the same way.
		scene.matrixAutoUpdate = false;
		const registry = new CardRegistry();
		const poses = seedBoard(registry);
		render(CardsSceneRoot, {
			context: new Map<unknown, unknown>([[CARD_REGISTRY_KEY, registry]]),
			props: { scene }
		});
		await settle();
		// The first frames build every matrix once.
		runTasks();
		scene.updateMatrixWorld();
		runTasks();
		scene.updateMatrixWorld();
		return { scene, poses };
	}

	/** One frame as the renderer runs it: effects flush first, then every task,
	 *  then three's matrix pass, with no flush in between. Returns that pass's
	 *  work and how many world matrices disagree with their own position,
	 *  rotation and scale afterwards. */
	async function frame(scene: Scene) {
		await settle();
		runTasks();
		const work = measureMatrixWork(scene, 1);
		const stale = staleMatrixCount(scene);
		// `staleMatrixCount` unfreezes the tree to compare it; a real renderer
		// leaves every card mesh frozen after its own change, so restore that
		// before another frame is measured.
		freezeTree(scene);
		return { work, stale };
	}

	function cardRoots(scene: Scene): Object3D[] {
		return scene.children.filter((child) => child.userData.cardId !== undefined);
	}

	function cardRoot(scene: Scene, index: number): Object3D {
		return cardRoots(scene)[index];
	}

	function deepestMeshWorldPosition(root: Object3D): Vector3 {
		let deepest: Object3D = root;
		root.traverse((object) => {
			if ("isMesh" in object) deepest = object;
		});
		return new Vector3().setFromMatrixPosition(deepest.matrixWorld);
	}

	it("builds one root object per card", async () => {
		const { scene } = await mountBoard();
		const roots = cardRoots(scene);
		expect(roots).toHaveLength(BOARD_CARDS);
		expect(new Set(roots).size).toBe(BOARD_CARDS);
	});

	it("leaves every card upright when the board yaw source moves", async () => {
		const { scene } = await mountBoard();
		const before = subtreeMatrices(cardRoot(scene, 0), scene);

		// The spin is gone and the yaw is always 0; a card pose is board-local,
		// so nothing can turn behind the anchor resolvers' back.
		storeTableSpin.boardRotationY = 0.5;
		const { work, stale } = await frame(scene);

		expect(work.composes).toBe(0);
		expect(stale).toBe(0);
		expect(subtreeMatrices(cardRoot(scene, 0), scene)).toEqual(before);
		storeTableSpin.boardRotationY = 0;
		await frame(scene);
	});

	it("does no matrix work for a board that is not moving", async () => {
		const { scene } = await mountBoard();
		runTasks();
		const idle = measureMatrixWork(scene, 10);
		expect(idle).toEqual({ composes: 0, worldRecomputes: 0 });
		expect(staleMatrixCount(scene)).toBe(0);
	});

	it("rebuilds only the card whose pose changed", async () => {
		const { scene, poses } = await mountBoard();
		const moving = cardRoot(scene, DISCARD_TOP_INDEX);
		const before = deepestMeshWorldPosition(moving);

		poses[DISCARD_TOP_INDEX].x += 1.5;
		const { work, stale } = await frame(scene);

		expect(deepestMeshWorldPosition(moving).x).toBeCloseTo(before.x + 1.5);
		// One card holds a handful of objects; the other 69 stay untouched.
		expect(work.composes).toBeLessThan(10);
		expect(work.worldRecomputes).toBeLessThan(10);
		expect(stale).toBe(0);
	});

	function subtreeMatrices(root: Object3D, _scene?: Scene): number[][] {
		const matrices: number[][] = [];
		root.traverse((object) => matrices.push([...object.matrixWorld.elements]));
		return matrices;
	}

	// A flip turn swaps which face shows but moves no object, so it is the one
	// change that leaves every matrix as it was.
	it.each<[string, (pose: FlightPose) => void, boolean]>([
		["position y", (pose) => (pose.y += 0.4), true],
		["position z", (pose) => (pose.z -= 0.7), true],
		["spin", (pose) => (pose.spinDeg += 37), true],
		["flip", (pose) => (pose.flipDeg = 90), true],
		["flip axis", (pose) => ((pose.flipDeg = 45), (pose.flipAxis = "y")), true],
		["scale", (pose) => (pose.scale = 0.5), true],
		["hover lift", (pose) => (pose.liftT = 1), true],
		["push", (pose) => (pose.pushX = 0.6), true],
		["hover spin", (pose) => (pose.hoverSpinDeg = 12), true],
		["drag", (pose) => (pose.dragT = 1), true],
		["turned", (pose) => (pose.turned = true), false]
	])("still lands a pose change: %s", async (_name, change, moves) => {
		const { scene, poses } = await mountBoard();
		const moving = cardRoot(scene, DISCARD_TOP_INDEX);
		const before = subtreeMatrices(moving);

		change(poses[DISCARD_TOP_INDEX]);
		const { stale } = await frame(scene);

		expect(stale).toBe(0);
		if (moves) expect(subtreeMatrices(moving)).not.toEqual(before);
	});

	it("moves a hand card's whole subtree when its pose changes", async () => {
		const { scene, poses } = await mountBoard();
		const moving = cardRoot(scene, 0);
		const before = deepestMeshWorldPosition(moving);

		poses[0].x -= 2;
		poses[0].y += 0.3;
		const { stale } = await frame(scene);

		const after = deepestMeshWorldPosition(moving);
		expect(after.x).toBeCloseTo(before.x - 2);
		expect(after.y).toBeCloseTo(before.y + 0.3);
		expect(stale).toBe(0);
	});
});
