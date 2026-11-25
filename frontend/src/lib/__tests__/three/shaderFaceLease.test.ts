import { describe, it, expect, vi, afterEach } from "vitest";
import type { Component } from "svelte";
import { ShaderMaterial, Texture } from "three";
import RealThree from "./RealThree.svelte";
import { setRealName, clearTasks, registerTask } from "./realThree";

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

// Every card of this fixture resolves a mod shader face, so the shader branch
// draws the card and the atlas face material is never used.
vi.mock("$components/game/three/renderedFace", async (importOriginal) => {
	const actual = await importOriginal<typeof import("$components/game/three/renderedFace")>();
	return {
		...actual,
		renderedFaceFromComposed: (
			composed: Parameters<typeof actual.renderedFaceFromComposed>[0],
			token: Parameters<typeof actual.renderedFaceFromComposed>[1]
		) => ({
			...actual.renderedFaceFromComposed(composed, token),
			shader: { url: "https://assets.example/card.glsl", hash: "abc123", params: [] }
		})
	};
});

vi.mock("$components/game/three/assetShaders", () => ({
	assetShaders: {
		acquire: () =>
			Promise.resolve({ source: "vec4 cardBody() { return vec4(1.0); }", release: () => {} })
	}
}));

import { cleanup } from "@testing-library/svelte";
import {
	cardMaterialParts,
	cardMaterialRefCount
} from "$components/game/three/cardMaterialStore.svelte";
import { drawn, mountCardsWithFaces, settle } from "./cardsScene";

afterEach(async () => {
	cleanup();
	clearTasks();
	await settle();
});

describe("a mod shader face card", () => {
	it("draws the shader and holds no lease on a face material", async () => {
		const { scene } = await mountCardsWithFaces(1);
		const shaderMesh = drawn(scene).find((mesh) => mesh.material instanceof ShaderMaterial);
		expect(shaderMesh).toBeDefined();
		const material = shaderMesh?.material as ShaderMaterial;
		const face = material.uniforms.uFace.value as Texture;

		expect(cardMaterialRefCount("face", cardMaterialParts.face(face, false, true))).toBe(0);
	});
});
