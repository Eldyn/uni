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

vi.mock("$components/game/three/textures", () => {
	// `loadSilhouette` caches by URL, so every card shares one silhouette
	// texture. Two calls must not hand back two textures.
	const silhouettes = new Map<string, Texture>();
	return {
		loadTexture: vi.fn(() => Promise.resolve(new Texture())),
		loadSilhouette: vi.fn((url: string) => {
			let texture = silhouettes.get(url);
			if (texture === undefined) {
				texture = new Texture();
				silhouettes.set(url, texture);
			}
			return Promise.resolve(texture);
		})
	};
});

import { render, cleanup } from "@testing-library/svelte";
import { flushSync, tick } from "svelte";
import { CardRegistry, CARD_REGISTRY_KEY } from "$components/game/animation/cardRegistry.svelte";
import { createDefaultFlightPose, type FlightPose } from "$components/game/animation/renderContext";
import { assetTextures } from "$components/game/three/assetTextures";
import { cardMaterialLeaseCount } from "$components/game/three/cardMaterialStore.svelte";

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

const EMOJI_FACE = { kind: "emoji", label: "★" } as const;

async function mountBoard(count = IDENTICAL_CARDS, cardFace?: { kind: string; label: string }) {
	const scene = new Scene();
	scene.matrixAutoUpdate = false;
	const registry = new CardRegistry();
	const poses: FlightPose[] = [];
	for (let i = 0; i < count; i++) {
		const meta = {
			type: "blue",
			value: "4",
			members: {},
			properties: {},
			...(cardFace ? { face: cardFace } : {})
		};
		poses.push(registry.ensureEntry(String(i + 1), createDefaultFlightPose({ x: 0.02 * i }), meta));
		registry.setDecoration(String(i + 1), {
			opacity: 1,
			highlight: { color: "#ffe27a" }
		});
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

/** The meshes that carry the atlas face shader: a card's face plane. */
function faceMeshes(scene: Scene): Mesh[] {
	return drawn(scene).filter((mesh) => mesh.geometry.getAttribute("aUvRectFront") !== undefined);
}

function rectOf(geometry: Mesh["geometry"], name: string): number[] {
	const attribute = geometry.getAttribute(name);
	return [attribute.getX(0), attribute.getY(0), attribute.getZ(0), attribute.getW(0)];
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

	it("keeps the face rect attributes current when the card turns", async () => {
		const { scene, poses } = await mountBoard();
		const geometry = faceMeshes(scene)[0].geometry;
		const frontBefore = rectOf(geometry, "aUvRectFront");
		const backBefore = rectOf(geometry, "aUvRectBack");
		expect(frontBefore).not.toEqual(backBefore);
		poses[0].turned = true;
		await settle();
		expect(rectOf(geometry, "aUvRectFront")).toEqual(backBefore);
		expect(rectOf(geometry, "aUvRectBack")).toEqual(frontBefore);
	});

	it("shares one face material across identical cards", async () => {
		const scene = await mountIdenticalCards();
		const faces = faceMeshes(scene);
		expect(faces.length).toBe(IDENTICAL_CARDS);
		expect(new Set(faces.map((mesh) => mesh.material)).size).toBe(1);
	});

	it("shares one shadow material and one rim material across identical cards", async () => {
		const scene = await mountIdenticalCards();
		const materials = new Set(drawn(scene).map((mesh) => mesh.material));
		console.info(
			`MATERIALS cards=${IDENTICAL_CARDS} meshes=${drawn(scene).length} count=${materials.size}`
		);
		expect(materials.size).toBe(3);
	});

	it("shares one art material between two cards with the same art", async () => {
		const glyph = assetTextures.getGlyph(EMOJI_FACE.label);
		const scene = await mountBoard(2, EMOJI_FACE);
		const artMeshes = drawn(scene.scene).filter((mesh) => mesh.material.map === glyph);
		expect(artMeshes.length).toBe(2);
		expect(new Set(artMeshes.map((mesh) => mesh.material)).size).toBe(1);
	});

	it("writes no uniforms while drawing a card that did not change", async () => {
		const scene = await mountIdenticalCards();
		expect(uniformWritesPerFrame(scene)).toBe(0);
	});

	it("leaves no live lease behind when the cards unmount", async () => {
		await mountBoard(4, EMOJI_FACE);
		expect(cardMaterialLeaseCount()).toBeGreaterThan(0);
		cleanup();
		await settle();
		expect(cardMaterialLeaseCount()).toBe(0);
	});
});
