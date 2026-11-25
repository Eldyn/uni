import { describe, it, expect, vi, afterEach } from "vitest";
import type { Component } from "svelte";
import { Material, Mesh, Scene, Texture, Vector4 } from "three";
import RealThree from "./RealThree.svelte";
import CardsSceneRoot from "./CardsSceneRoot.svelte";
import { setRealName, registerTask, clearTasks, runTasks } from "./realThree";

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

const IDENTICAL_CARDS = 40;
const FRAMES = 5;

async function settle(): Promise<void> {
	for (let i = 0; i < 6; i++) {
		await tick();
		flushSync();
	}
}

async function mountIdenticalCards() {
	const { scene } = await mountBoard();
	return scene;
}

async function mountBoard() {
	const scene = new Scene();
	scene.matrixAutoUpdate = false;
	const registry = new CardRegistry();
	const poses: FlightPose[] = [];
	for (let i = 0; i < IDENTICAL_CARDS; i++) {
		const meta = { type: "blue", value: "4", members: {}, properties: {} };
		poses.push(registry.ensureEntry(String(i + 1), createDefaultFlightPose({ x: 0.02 * i }), meta));
		registry.setDecoration(String(i + 1), { tableBound: true });
	}
	render(CardsSceneRoot, {
		context: new Map<unknown, unknown>([[CARD_REGISTRY_KEY, registry]]),
		props: { scene }
	});
	await settle();
	runTasks();
	return { scene, poses };
}

function drawn(scene: Scene): Mesh[] {
	const meshes: Mesh[] = [];
	scene.traverse((object) => {
		if ("isMesh" in object) meshes.push(object as Mesh);
	});
	return meshes;
}

/** The renderer calls the material's `onBeforeRender` once per draw, before `setProgram`. */
function uniformWritesPerFrame(scene: Scene): number {
	const meshes = drawn(scene);
	const write = vi.spyOn(Vector4.prototype, "set");
	for (let frame = 0; frame < FRAMES; frame++) {
		for (const mesh of meshes) {
			const material = mesh.material as Material;
			material.onBeforeRender({} as never, scene, {} as never, mesh.geometry, mesh, {} as never);
		}
	}
	const writes = write.mock.calls.length / FRAMES;
	write.mockRestore();
	return writes;
}

describe("card material churn", () => {
	afterEach(() => {
		cleanup();
		clearTasks();
	});

	it("reports the material count and the per-frame uniform writes", async () => {
		const scene = await mountIdenticalCards();
		const meshes = drawn(scene);
		const materials = new Set(meshes.map((mesh) => mesh.material));
		const writes = uniformWritesPerFrame(scene);
		console.info(
			`CHURN cards=${IDENTICAL_CARDS} meshes=${meshes.length} materials=${materials.size} writesPerFrame=${writes}`
		);
		expect(materials.size).toBeGreaterThan(0);
	});

	it("keeps the face rect uniforms current when the card turns", async () => {
		const { scene, poses } = await mountBoard();
		const faceMaterial = (drawn(scene)[0].material as Material).userData;
		const front = faceMaterial.uUvRectFront as Vector4;
		const back = faceMaterial.uUvRectBack as Vector4;
		const frontBefore = front.clone();
		const backBefore = back.clone();
		expect(frontBefore.equals(backBefore)).toBe(false);
		poses[0].turned = true;
		await settle();
		expect(front.equals(backBefore)).toBe(true);
		expect(back.equals(frontBefore)).toBe(true);
	});

	it("writes no uniforms while drawing a card that did not change", async () => {
		const scene = await mountIdenticalCards();
		expect(uniformWritesPerFrame(scene)).toBe(0);
	});
});
