import { describe, it, expect, vi, afterEach } from "vitest";
import type { Component } from "svelte";
import { Texture } from "three";
import RealThree from "./RealThree.svelte";
import { attributesAtCreation, clearTasks, registerTask, setRealName } from "./realThree";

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

import { cleanup } from "@testing-library/svelte";
import { drawn, mountCardsWithFaces, settle } from "./cardsScene";

afterEach(async () => {
	cleanup();
	clearTasks();
	await settle();
});

describe("the face geometry", () => {
	it("carries its attributes the moment it exists, not one effect later", async () => {
		const { scene } = await mountCardsWithFaces(1);
		const face = drawn(scene).find((mesh) => mesh.geometry.getAttribute("aUvRectFront"));
		expect(face).toBeDefined();

		expect(attributesAtCreation(face!.geometry)).toEqual(
			expect.arrayContaining([
				"position",
				"normal",
				"uv",
				"color",
				"aGlint",
				"aUvRectFront",
				"aUvRectBack"
			])
		);
	});
});
