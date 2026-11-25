import { describe, it, expect, vi, afterEach } from "vitest";
import type { Component } from "svelte";
import { Mesh, Scene } from "three";
import RealThree from "./RealThree.svelte";
import LayerSceneRoot from "./LayerSceneRoot.svelte";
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
		useTask: () => {}
	};
});

import { render, cleanup } from "@testing-library/svelte";
import { flushSync, tick } from "svelte";

async function settle(): Promise<void> {
	for (let i = 0; i < 4; i++) {
		await tick();
		flushSync();
	}
}

function layerMesh(scene: Scene): Mesh {
	let found: Mesh | undefined;
	scene.traverse((object) => {
		if (found === undefined && "isMesh" in object) found = object as Mesh;
	});
	if (found === undefined) throw new Error("no layer mesh mounted");
	return found;
}

afterEach(() => {
	cleanup();
	clearTasks();
});

describe("AtlasLayerMesh: a stock material over a baked rect", () => {
	it("bakes the atlas rect into the plane uv and the tint into the vertex colour", async () => {
		const scene = new Scene();
		const entry = { page: 0, u0: 0.125, v0: 0.25, u1: 0.375, v1: 0.5 };

		render(LayerSceneRoot, {
			props: { scene, entry, color: "#ff0000", opacity: 0.75 }
		});
		await settle();

		const mesh = layerMesh(scene);
		const uv = mesh.geometry.getAttribute("uv");
		expect([...uv.array]).toEqual([0.125, 0.5, 0.375, 0.5, 0.125, 0.25, 0.375, 0.25]);

		const color = mesh.geometry.getAttribute("color");
		expect(color.itemSize).toBe(4);
		expect([...color.array].slice(0, 4)).toEqual([1, 0, 0, 0.75]);
	});

	it("draws through a stock MeshBasicMaterial with the rect in the geometry only", async () => {
		const scene = new Scene();
		const entry = { page: 0, u0: 0, v0: 0, u1: 0.25, v1: 0.25 };

		render(LayerSceneRoot, { props: { scene, entry } });
		await settle();

		const material = layerMesh(scene).material;
		expect(material.type).toBe("MeshBasicMaterial");
		expect(material.userData.shader).toBeUndefined();
		expect(material.customProgramCacheKey()).not.toContain("AtlasLayerPlane");
	});
});
