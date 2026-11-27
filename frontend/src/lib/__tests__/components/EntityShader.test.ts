// EntityShader's Threlte surface is mocked (no GL context): the T proxy builds
// real three objects, so the tests read the material the component hands to
// its mesh and drive the captured useTask callback directly. The face texture
// comes from a mocked asset cache.

import { describe, it, expect, vi, afterEach } from "vitest";
import { DataTexture, Texture } from "three";

const { invalidateSpy, releaseSpy, getImageSpy, faceState } = vi.hoisted(() => ({
	invalidateSpy: vi.fn(),
	releaseSpy: vi.fn(),
	getImageSpy: vi.fn(),
	faceState: { texture: null as unknown }
}));

vi.mock("@threlte/core", async () => {
	const { default: RealThree } = await import("../three/RealThree.svelte");
	const { setRealName, registerTask } = await import("../three/realThree");
	return {
		T: new Proxy(
			{},
			{
				get: (_target, name) => {
					return (anchor: unknown, props: unknown) => {
						setRealName(String(name));
						return (RealThree as unknown as (a: unknown, p: unknown) => unknown)(anchor, props);
					};
				}
			}
		),
		useTask: (task: (delta: number) => void) => registerTask(task),
		useThrelte: () => ({ invalidate: invalidateSpy })
	};
});

vi.mock("@threlte/extras", async () => {
	const { default: RealThree } = await import("../three/RealThree.svelte");
	const { setRealName } = await import("../three/realThree");
	return {
		Billboard: (anchor: unknown, props: unknown) => {
			setRealName("Group");
			return (RealThree as unknown as (a: unknown, p: unknown) => unknown)(anchor, props);
		}
	};
});

vi.mock("$components/game/three/assetShaders", () => ({
	assetShaders: {
		acquire: () =>
			Promise.resolve({
				source: "vec4 modFragment(vec2 uv, vec4 face) { return face; }",
				release: releaseSpy
			})
	}
}));

vi.mock("$components/game/three/assetTextures", () => ({
	assetTextures: {
		getImage: (hash: string, url: string) => {
			getImageSpy(hash, url);
			return faceState.texture;
		}
	},
	contentHashFromUrl: () => null
}));

import { render, cleanup } from "@testing-library/svelte";
import EntityShader from "$components/game/three/EntityShader.svelte";
import type { Entity } from "$components/game/entity/registry";
import { createdObjects, clearCreatedObjects, clearTasks, runTasks } from "../three/realThree";

const entity: Entity = {
	instanceId: 1,
	defId: "test:bomb_visual",
	components: {},
	state: { velocity: [2, 0, 0] }
};

const visual = {
	kind: "shader" as const,
	url: "/assets/test/bomb/shader/high/abc",
	hash: "abc123",
	size: 0.8,
	params: [[0.35, 2.2, 0.06, 0.86]],
	face: { url: "/assets/test/bomb/sprite/high/def", hash: "def456" }
};

const withoutFace = {
	kind: "shader" as const,
	url: "/assets/test/bomb/shader/high/abc",
	hash: "abc123",
	size: 0.8,
	params: []
};

async function flush(): Promise<void> {
	await new Promise((resolve) => setTimeout(resolve, 10));
}

function shaderMaterial(): import("three").ShaderMaterial {
	const mesh = createdObjects.find((object) => (object as import("three").Mesh).isMesh);
	if (mesh === undefined) throw new Error("no shader mesh mounted");
	return (mesh as import("three").Mesh).material as import("three").ShaderMaterial;
}

afterEach(() => {
	cleanup();
	clearTasks();
	clearCreatedObjects();
	vi.clearAllMocks();
	faceState.texture = null;
});

describe("EntityShader", () => {
	it("starts on the white face and swaps when the image arrives", async () => {
		const texture = new Texture();
		faceState.texture = texture;
		render(EntityShader, { entity, visual });
		await flush();
		const material = shaderMaterial();
		expect(material.uniforms.uFace.value).toBeInstanceOf(DataTexture);
		expect(material.uniforms.uFace.value).not.toBe(texture);
		texture.image = {} as unknown as HTMLImageElement;
		runTasks(0.016);
		expect(material.uniforms.uFace.value).toBe(texture);
	});

	it("keeps the white face when none is declared", async () => {
		render(EntityShader, { entity, visual: withoutFace });
		await flush();
		const material = shaderMaterial();
		expect(material.uniforms.uFace.value).toBeInstanceOf(DataTexture);
		expect(getImageSpy).not.toHaveBeenCalled();
	});

	it("uploads the integrated travel", async () => {
		faceState.texture = new Texture();
		render(EntityShader, { entity, visual });
		await flush();
		const material = shaderMaterial();
		runTasks(0.05);
		runTasks(0.05);
		const travel = material.uniforms.uTravel.value as number[];
		expect(travel[0]).toBeCloseTo(0.2, 5);
	});

	it("disposes its material and white texture, not the shared face texture", async () => {
		const texture = new Texture();
		texture.image = {} as unknown as HTMLImageElement;
		faceState.texture = texture;
		const { unmount } = render(EntityShader, { entity, visual });
		await flush();
		const material = shaderMaterial();
		const white = material.uniforms.uFace.value as Texture;
		const whiteDispose = vi.spyOn(white, "dispose");
		const faceDispose = vi.spyOn(texture, "dispose");
		const materialDispose = vi.spyOn(material, "dispose");
		unmount();
		expect(materialDispose).toHaveBeenCalled();
		expect(whiteDispose).toHaveBeenCalled();
		expect(faceDispose).not.toHaveBeenCalled();
		expect(releaseSpy).toHaveBeenCalled();
	});
});
