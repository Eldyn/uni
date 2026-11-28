import { describe, it, expect, vi, afterEach } from "vitest";
import type { Component } from "svelte";
import { Scene, Texture, type Material, type Mesh } from "three";
import RealThree from "./RealThree.svelte";
import CardsSceneRoot from "./CardsSceneRoot.svelte";
import SpriteSceneRoot from "./SpriteSceneRoot.svelte";
import { clearTasks, setRealName } from "./realThree";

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
		useTask: () => {}
	};
});

const silhouettes = new Map<string, Texture>();
vi.mock("$components/game/three/textures", () => ({
	loadTexture: vi.fn(() => Promise.resolve(new Texture())),
	loadSilhouette: vi.fn((url: string) => {
		let texture = silhouettes.get(url);
		if (texture === undefined) {
			texture = new Texture();
			silhouettes.set(url, texture);
		}
		return Promise.resolve(texture);
	})
}));

import { flushSync, mount, unmount } from "svelte";
import { CardRegistry, CARD_REGISTRY_KEY } from "$components/game/animation/cardRegistry.svelte";
import { createDefaultFlightPose } from "$components/game/animation/renderContext";
import { assetTextures } from "$components/game/three/assetTextures";
import { fallbackCardMaterial } from "$components/game/three/cardMaterialStore.svelte";

const EMOJI_FACE = { kind: "emoji", label: "★" } as const;
const mounted: unknown[] = [];

function drawn(scene: Scene): Mesh[] {
	const meshes: Mesh[] = [];
	scene.traverse((object) => {
		if ("isMesh" in object) meshes.push(object as Mesh);
	});
	return meshes;
}

/** The part of three's `projectObject` that reads each mesh's material. */
function projectMeshes(scene: Scene): void {
	for (const mesh of drawn(scene)) {
		const material = mesh.material as Material;
		void material.visible;
	}
}

afterEach(() => {
	for (const component of mounted) unmount(component as never);
	mounted.length = 0;
	clearTasks();
});

describe("a mesh never has an undefined material", () => {
	it("survives a warm-up render of a composite card with a shadow, before effects flush", () => {
		const scene = new Scene();
		const registry = new CardRegistry();
		const shadowTexture = new Texture();
		registry.ensureEntry("1", createDefaultFlightPose(), {
			type: "blue",
			value: "4",
			members: {},
			properties: {},
			face: EMOJI_FACE
		});
		registry.setDecoration("1", {
			opacity: 1,
			shadow: { texture: shadowTexture, offsetX: 0.08, dropZ: 0.05, opacity: 0.35 },
			highlight: { color: "#ffe27a" }
		});

		mounted.push(
			mount(CardsSceneRoot, {
				target: document.body,
				props: { scene },
				context: new Map<unknown, unknown>([[CARD_REGISTRY_KEY, registry]])
			})
		);

		const meshes = drawn(scene);
		expect(() => projectMeshes(scene)).not.toThrow();
		// The shadow is an instanced batch built by the frame task, so it is not
		// one of the per-card meshes that must already hold the fallback.
		expect(
			meshes.filter((mesh) => mesh.material === fallbackCardMaterial).length
		).toBeGreaterThanOrEqual(4);

		flushSync();
		const maps = meshes.map((mesh) => (mesh.material as { map?: unknown }).map);
		expect(maps).toContain(assetTextures.getGlyph(EMOJI_FACE.label));
		expect(meshes.filter((mesh) => mesh.geometry.userData.cardBaseUv !== undefined).length).toBe(3);
	});

	it("survives a warm-up render of a sprite plane, before effects flush", () => {
		const scene = new Scene();
		mounted.push(
			mount(SpriteSceneRoot, {
				target: document.body,
				props: { scene, texture: new Texture() }
			})
		);

		const meshes = drawn(scene);
		expect(meshes.length).toBe(2);
		expect(() => projectMeshes(scene)).not.toThrow();
		expect(meshes.every((mesh) => mesh.material === fallbackCardMaterial)).toBe(true);
	});
});
