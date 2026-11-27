// EntityModel and EntitySprite apply the live pose scale to their root group.
// The Threlte surface is mocked, so a missing `root.scale.setScalar` call
// leaves the group at 1 and fails these assertions.

import { describe, it, expect, vi, afterEach } from "vitest";
import { Texture } from "three";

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
		useThrelte: () => ({ invalidate: vi.fn() })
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

vi.mock("$components/game/three/assetModels", () => ({
	assetModels: { acquire: () => Promise.resolve(null) }
}));

vi.mock("$components/game/three/assetTextures", () => ({
	assetTextures: {
		getImage: () => new Texture(),
		getGlyph: () => new Texture()
	},
	contentHashFromUrl: () => null
}));

import { render, cleanup } from "@testing-library/svelte";
import EntityModel from "$components/game/three/EntityModel.svelte";
import EntitySprite from "$components/game/three/EntitySprite.svelte";
import { createdObjects, clearCreatedObjects, clearTasks, runTasks } from "../three/realThree";

const entity = {
	instanceId: 1,
	defId: "test:probe",
	components: {},
	state: { scale: 2, position: [1, 2, 3] }
};

const modelVisual = {
	kind: "model" as const,
	url: "/assets/test/probe/model/high/abc",
	hash: "abc123",
	size: 1,
	playback: { loop: "repeat" as const, speed: 1, fade: 0 }
};

const spriteVisual = {
	kind: "sprite" as const,
	url: "/assets/test/probe/sprite/high/def",
	hash: "def456",
	size: 1
};

function rootGroup(): import("three").Group {
	const group = createdObjects.find((object) => object.type === "Group");
	if (group === undefined) throw new Error("no root group mounted");
	return group as import("three").Group;
}

afterEach(() => {
	cleanup();
	clearTasks();
	clearCreatedObjects();
});

describe("entity renderers", () => {
	it("scales the EntityModel root by the live pose", () => {
		render(EntityModel, { entity, visual: modelVisual });
		runTasks(0.016);
		expect(rootGroup().scale.x).toBe(2);
		expect(rootGroup().position.toArray()).toEqual([1, 2, 3]);
	});

	it("scales the EntitySprite root by the live pose", () => {
		render(EntitySprite, { entity, visual: spriteVisual });
		runTasks(0.016);
		expect(rootGroup().scale.x).toBe(2);
		expect(rootGroup().position.toArray()).toEqual([1, 2, 3]);
	});
});
