import { describe, it, expect, vi, afterEach } from "vitest";
import type { Component } from "svelte";
import { Texture } from "three";
import RealThree from "./RealThree.svelte";
import { setRealName, clearTasks } from "./realThree";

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
import { registerTask } from "./realThree";
import {
	cardMaterialLeaseCount,
	cardMaterialParts,
	cardMaterialRefCount
} from "$components/game/three/cardMaterialStore.svelte";
import { assetTextures } from "$components/game/three/assetTextures";
import { EMOJI_FACE, meshesWithMap, mountCardsWithFaces, settle } from "./cardsScene";

afterEach(async () => {
	cleanup();
	clearTasks();
	await settle();
});

describe("a card releases the lease of a site it no longer draws", () => {
	it("releases the rim lease when the highlight goes away", async () => {
		const { registry } = await mountCardsWithFaces(2);
		for (const id of ["1", "2"]) registry.setDecoration(id, { highlight: { color: "#ffe27a" } });
		await settle();
		const withRims = cardMaterialLeaseCount();
		expect(withRims).toBeGreaterThan(0);

		registry.setDecoration("1", { highlight: undefined });
		await settle();

		expect(cardMaterialLeaseCount()).toBe(withRims - 1);
	});

	it("releases the art lease when the face no longer has art", async () => {
		const { scene, registry, poses } = await mountCardsWithFaces(2, EMOJI_FACE);
		const glyph = assetTextures.getGlyph(EMOJI_FACE.label);
		const artMeshes = meshesWithMap(scene, glyph);
		expect(artMeshes.length).toBe(2);
		const artTexture = (artMeshes[0].material as { map: Texture }).map;
		const artParts = cardMaterialParts.art(artTexture, false, true);
		expect(cardMaterialRefCount("art", artParts)).toBe(4);

		registry.ensureEntry("1", poses[0], {
			type: "blue",
			value: "4",
			members: {},
			properties: {}
		});
		await settle();

		expect(cardMaterialRefCount("art", artParts)).toBe(2);
	});
});
