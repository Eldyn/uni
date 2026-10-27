import { describe, expect, it } from "vitest";
import {
	DEFAULT_EMOJI_SIZE,
	DEFAULT_SPRITE_SIZE,
	entityPose,
	entityVisual
} from "$components/game/entity/entityVisual";
import { EntityRuntime } from "$components/game/entity/entityRuntime.svelte";
import type { Entity } from "$components/game/entity/registry";

function entity(components: Record<string, unknown>, state: Record<string, unknown> = {}): Entity {
	return { instanceId: 1, defId: "test:entity", components, state };
}

describe("entityVisual", () => {
	it("reads an emoji glyph and its size", () => {
		expect(entityVisual(entity({ "visual.emoji": { glyph: "🎲", size: 0.4 } }))).toEqual({
			kind: "emoji",
			glyph: "🎲",
			size: 0.4
		});
		expect(entityVisual(entity({ "visual.emoji": { glyph: "🎲" } }))).toEqual({
			kind: "emoji",
			glyph: "🎲",
			size: DEFAULT_EMOJI_SIZE
		});
	});

	it("reads a sprite URL and its size", () => {
		expect(
			entityVisual(entity({ "visual.sprite": { sprite: "/assets/mod/a/b/c/hash", size: 2 } }))
		).toEqual({ kind: "sprite", url: "/assets/mod/a/b/c/hash", size: 2 });
		expect(entityVisual(entity({ "visual.sprite": { sprite: "/assets/mod/a/b/c/hash" } }))).toEqual(
			{ kind: "sprite", url: "/assets/mod/a/b/c/hash", size: DEFAULT_SPRITE_SIZE }
		);
	});

	it("prefers the server-resolved URL and carries its hash", () => {
		const visual = entityVisual(
			entity({
				"visual.sprite": {
					sprite: "dice",
					url: "https://assets.example/mods/a/b/sprite/2/0123456789abcdef",
					hash: "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef",
					size: 2
				}
			})
		);

		expect(visual).toEqual({
			kind: "sprite",
			url: "https://assets.example/mods/a/b/sprite/2/0123456789abcdef",
			hash: "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef",
			size: 2
		});
	});

	it("falls back to the authored sprite token when the URL is unusable", () => {
		for (const url of [undefined, null, "", 7, {}]) {
			expect(
				entityVisual(entity({ "visual.sprite": { sprite: "/assets/mod/a/b/c/hash", url } }))
			).toEqual({ kind: "sprite", url: "/assets/mod/a/b/c/hash", size: DEFAULT_SPRITE_SIZE });
		}
	});

	it("omits a hash that is not a non-empty string", () => {
		for (const hash of [undefined, null, "", 7, {}]) {
			const visual = entityVisual(
				entity({ "visual.sprite": { sprite: "/assets/mod/a/b/c/hash", hash } })
			);
			expect(visual).toEqual({
				kind: "sprite",
				url: "/assets/mod/a/b/c/hash",
				size: DEFAULT_SPRITE_SIZE
			});
			expect(visual).not.toHaveProperty("hash");
		}
	});

	it("returns null for a model-only or malformed entity", () => {
		expect(entityVisual(entity({ "visual.model": { model: "dice" } }))).toBeNull();
		expect(entityVisual(entity({ "visual.emoji": { glyph: "" } }))).toBeNull();
		expect(entityVisual(entity({ "visual.sprite": { sprite: 7 } }))).toBeNull();
		expect(entityVisual(entity({ "visual.sprite": { sprite: "", url: "" } }))).toBeNull();
		expect(entityVisual(entity({ "visual.sprite": { url: 7 } }))).toBeNull();
		expect(entityVisual(entity({ "visual.sprite": {} }))).toBeNull();
		expect(entityVisual(entity({}))).toBeNull();
	});

	it("falls back to sane sizes for non-positive values", () => {
		expect(entityVisual(entity({ "visual.emoji": { glyph: "🎲", size: 0 } }))).toMatchObject({
			size: DEFAULT_EMOJI_SIZE
		});
		expect(entityVisual(entity({ "visual.sprite": { sprite: "/a", size: -2 } }))).toMatchObject({
			size: DEFAULT_SPRITE_SIZE
		});
	});
});

describe("entityPose", () => {
	it("adds the motion offset to the position", () => {
		const pose = entityPose(entity({}, { position: [1, 2, 3], offset: [0.5, -1, 2] }));

		expect(pose.position).toEqual([1.5, 1, 5]);
	});

	it("rotates around the spin axis, defaulting to y", () => {
		expect(entityPose(entity({}, { angle: Math.PI })).rotation).toEqual([0, Math.PI, 0]);
		expect(entityPose(entity({}, { angle: 1, spinAxis: "x" })).rotation).toEqual([1, 0, 0]);
		expect(entityPose(entity({}, { angle: 2, spinAxis: "z" })).rotation).toEqual([0, 0, 2]);
	});

	it("degrades a malformed state to the origin", () => {
		expect(entityPose(entity({}, { position: "nowhere", angle: "fast" }))).toEqual({
			position: [0, 0, 0],
			rotation: [0, 0, 0]
		});
	});
});

describe("EntityRuntime live view", () => {
	it("reflects spawn and despawn", () => {
		const runtime = new EntityRuntime();
		runtime.define("test:dice", { components: { "visual.emoji": { glyph: "🎲" } } });

		const id = runtime.spawn("test:dice");
		expect([...runtime.live.keys()]).toEqual([id]);
		expect(runtime.live.get(id)?.defId).toBe("test:dice");

		runtime.despawn(id);
		expect(runtime.live.size).toBe(0);
	});
});
