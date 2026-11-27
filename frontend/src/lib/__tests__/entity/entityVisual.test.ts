import { describe, expect, it } from "vitest";
import {
	DEFAULT_EMOJI_SIZE,
	DEFAULT_MODEL_SIZE,
	DEFAULT_SHADER_SIZE,
	DEFAULT_SPRITE_SIZE,
	entityPose,
	entityVisual
} from "$components/game/entity/entityVisual";
import { contentHashFromUrl } from "$components/game/assetHash";
import { EntityRuntime } from "$components/game/entity/entityRuntime.svelte";
import type { Entity } from "$components/game/entity/registry";
import { storeTableSpin } from "$stores/tableSpin.svelte";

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

	const SPRITE_URL = "/assets/uni/base/sprite/2/0123456789abcdef";
	const SPRITE_HASH = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
	const LEGACY_URL = "/assets/mod/a/b/sprite/2/fedcba9876543210";
	const MODEL_URL = "/assets/test/dice/model/high/f39a81e9848efd9c";
	const MODEL_HASH = "f39a81e9848efd9c9aa655bd66e6b7f54baccd2afd29f5d7740a95edaa204d27";

	it("reads a legacy hash-suffixed sprite URL and its size", () => {
		expect(entityVisual(entity({ "visual.sprite": { sprite: LEGACY_URL, size: 2 } }))).toEqual({
			kind: "sprite",
			url: LEGACY_URL,
			size: 2
		});
		expect(entityVisual(entity({ "visual.sprite": { sprite: LEGACY_URL } }))).toEqual({
			kind: "sprite",
			url: LEGACY_URL,
			size: DEFAULT_SPRITE_SIZE
		});
	});

	it("prefers the server-resolved URL and carries its hash", () => {
		const visual = entityVisual(
			entity({
				"visual.sprite": { sprite: "coin", url: SPRITE_URL, hash: SPRITE_HASH, size: 2 }
			})
		);

		expect(visual).toEqual({
			kind: "sprite",
			url: SPRITE_URL,
			hash: SPRITE_HASH,
			size: 2
		});
	});

	it("carries a parsed sheet and clip name on a resolved sprite", () => {
		const visual = entityVisual(
			entity({
				"visual.sprite": {
					sprite: "spark",
					url: SPRITE_URL,
					size: 0.5,
					animation: "spin",
					sheet: { columns: 2, rows: 1, fps: 8 }
				}
			})
		);
		expect(visual).toMatchObject({ kind: "sprite", animation: "spin", size: 0.5 });
		if (visual?.kind !== "sprite") throw new Error("expected a sprite");
		expect(visual.sheet?.columns).toBe(2);
		expect(visual.sheet?.clips[0].name).toBe("default");
	});

	it("drops an invalid sheet and keeps the static sprite", () => {
		const visual = entityVisual(
			entity({
				"visual.sprite": { sprite: "spark", url: SPRITE_URL, sheet: { columns: 0, rows: 0 } }
			})
		);
		expect(visual?.kind).toBe("sprite");
		if (visual?.kind !== "sprite") throw new Error("expected a sprite");
		expect(visual.sheet).toBeUndefined();
	});

	it("falls back to the authored URL when the resolved URL is unusable", () => {
		for (const url of [undefined, null, "", 7, {}]) {
			expect(entityVisual(entity({ "visual.sprite": { sprite: LEGACY_URL, url } }))).toEqual({
				kind: "sprite",
				url: LEGACY_URL,
				size: DEFAULT_SPRITE_SIZE
			});
		}
	});

	it("rejects a bare authored token as unrenderable", () => {
		expect(entityVisual(entity({ "visual.sprite": { sprite: "coin" } }))).toBeNull();
		expect(entityVisual(entity({ "visual.sprite": { sprite: "coin", size: 2 } }))).toBeNull();
		expect(
			entityVisual(entity({ "visual.sprite": { sprite: "/assets/cards/base.png" } }))
		).toBeNull();
	});

	it("returns null when only a hash is present", () => {
		expect(entityVisual(entity({ "visual.sprite": { hash: SPRITE_HASH } }))).toBeNull();
		expect(entityVisual(entity({ "visual.sprite": { hash: SPRITE_HASH, size: 2 } }))).toBeNull();
	});

	it("omits a non-verifiable hash so the URL prefix is used", () => {
		const malformed = [
			undefined,
			null,
			"",
			"   ",
			7,
			{},
			"0123456789abcde", // odd length
			"0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef00", // too long
			"zzzzzzzzzzzzzzzz" // not hex
		];
		for (const hash of malformed) {
			const visual = entityVisual(entity({ "visual.sprite": { url: SPRITE_URL, hash } }));
			expect(visual).toEqual({ kind: "sprite", url: SPRITE_URL, size: DEFAULT_SPRITE_SIZE });
			expect(visual).not.toHaveProperty("hash");
			if (visual?.kind !== "sprite") throw new Error("expected a sprite visual");
			expect(contentHashFromUrl(visual.url)).toBe("0123456789abcdef");
		}
	});

	it("accepts uppercase hex and base64url hashes", () => {
		for (const hash of [
			SPRITE_HASH.toUpperCase(),
			"A".repeat(43) // 32-byte digest as unpadded base64url
		]) {
			expect(entityVisual(entity({ "visual.sprite": { url: SPRITE_URL, hash } }))).toMatchObject({
				url: SPRITE_URL,
				hash
			});
		}
	});

	it("reads a resolved model URL, hash, size and clip", () => {
		expect(
			entityVisual(
				entity({
					"visual.model": {
						model: "dice",
						url: MODEL_URL,
						hash: MODEL_HASH,
						size: 0.4,
						animation: "tumble"
					}
				})
			)
		).toEqual({
			kind: "model",
			url: MODEL_URL,
			hash: MODEL_HASH,
			size: 0.4,
			animation: "tumble",
			playback: { loop: "repeat", speed: 1, fade: 0.15 }
		});
	});

	it("accepts a model URL whose suffix pins the hash", () => {
		expect(entityVisual(entity({ "visual.model": { model: "dice", url: MODEL_URL } }))).toEqual({
			kind: "model",
			url: MODEL_URL,
			size: DEFAULT_MODEL_SIZE,
			playback: { loop: "repeat", speed: 1, fade: 0.15 }
		});
	});

	it("uses visual playback defaults and lets the outcome override them", () => {
		const visual = entityVisual(
			entity(
				{
					"visual.model": {
						model: "dice",
						url: MODEL_URL,
						animation: "tumble",
						animation_loop: "once",
						animation_speed: 2,
						animation_fade: 0.3
					}
				},
				{
					outcome: { animation: "land_6", animation_loop: "repeat", animation_speed: 0.5 }
				}
			)
		);
		if (visual?.kind !== "model") throw new Error("expected a model");
		expect(visual.animation).toBe("land_6");
		expect(visual.playback).toEqual({ loop: "repeat", speed: 0.5, fade: 0.3 });
	});

	it("lets the bound outcome animation override the authored clip", () => {
		const components = {
			"visual.model": { model: "dice", url: MODEL_URL, hash: MODEL_HASH, animation: "tumble" }
		};
		expect(
			entityVisual(entity(components, { outcome: { animation: "land_6", sound: "clack" } }))
		).toMatchObject({ kind: "model", animation: "land_6" });
		expect(entityVisual(entity(components, { outcome: {} }))).toMatchObject({
			kind: "model",
			animation: "tumble"
		});
		expect(entityVisual(entity(components, { outcome: { animation: "" } }))).toMatchObject({
			kind: "model",
			animation: "tumble"
		});
	});

	it("rejects a model with no server-resolved URL", () => {
		expect(entityVisual(entity({ "visual.model": { model: "dice" } }))).toBeNull();
		expect(entityVisual(entity({ "visual.model": { model: MODEL_URL } }))).toBeNull();
		expect(entityVisual(entity({ "visual.model": { url: 7 } }))).toBeNull();
		expect(entityVisual(entity({ "visual.model": {} }))).toBeNull();
	});

	it("falls back to the default model size", () => {
		expect(
			entityVisual(entity({ "visual.model": { model: "dice", url: MODEL_URL, size: 0 } }))
		).toMatchObject({ size: DEFAULT_MODEL_SIZE });
	});

	const SHADER_URL = "/assets/test/glow/shader/high/0123456789abcdef";

	it("reads a resolved shader URL, hash, size and rows", () => {
		expect(
			entityVisual(
				entity({
					"visual.shader": {
						shader: "glow",
						url: SHADER_URL,
						hash: SPRITE_HASH,
						size: 0.5,
						parameters: [[1, 2], [3]]
					}
				})
			)
		).toEqual({
			kind: "shader",
			url: SHADER_URL,
			hash: SPRITE_HASH,
			size: 0.5,
			params: [[1, 2], [3]]
		});
	});

	it("defaults the shader size and zeroes malformed rows", () => {
		expect(
			entityVisual(
				entity({ "visual.shader": { shader: "glow", url: SHADER_URL, parameters: "bad" } })
			)
		).toEqual({ kind: "shader", url: SHADER_URL, size: DEFAULT_SHADER_SIZE, params: [] });
		expect(entityVisual(entity({ "visual.shader": { url: SHADER_URL, size: 0 } }))).toMatchObject({
			size: DEFAULT_SHADER_SIZE
		});
	});

	it("carries a server-resolved face sprite on a shader", () => {
		const visual = entityVisual(
			entity({
				"visual.shader": {
					shader: "bomb",
					url: SHADER_URL,
					face: "bomb_sprite",
					face_url: SPRITE_URL,
					face_hash: SPRITE_HASH
				}
			})
		);
		expect(visual).toMatchObject({ kind: "shader", face: { url: SPRITE_URL, hash: SPRITE_HASH } });
	});

	it("drops a bare face token and a non-verifiable face hash", () => {
		const bare = entityVisual(
			entity({ "visual.shader": { shader: "bomb", url: SHADER_URL, face: "bomb_sprite" } })
		);
		expect(bare).not.toHaveProperty("face");
		const weak = entityVisual(
			entity({ "visual.shader": { url: SHADER_URL, face_url: SPRITE_URL, face_hash: "bad" } })
		);
		expect(weak).toMatchObject({ face: { url: SPRITE_URL } });
		if (weak?.kind !== "shader") throw new Error("expected a shader");
		expect(weak.face).not.toHaveProperty("hash");
	});

	it("omits a non-verifiable shader hash", () => {
		const visual = entityVisual(entity({ "visual.shader": { url: SHADER_URL, hash: "deadbeef" } }));
		expect(visual).toMatchObject({ kind: "shader", url: SHADER_URL });
		expect(visual).not.toHaveProperty("hash");
	});

	it("rejects a shader with no server-resolved URL", () => {
		expect(entityVisual(entity({ "visual.shader": { shader: "glow" } }))).toBeNull();
		expect(entityVisual(entity({ "visual.shader": { url: 7 } }))).toBeNull();
		expect(entityVisual(entity({ "visual.shader": {} }))).toBeNull();
	});

	it("returns null for a malformed entity", () => {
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
		expect(
			entityVisual(entity({ "visual.sprite": { sprite: LEGACY_URL, size: -2 } }))
		).toMatchObject({ size: DEFAULT_SPRITE_SIZE });
	});
});

describe("entityPose", () => {
	it("adds the motion offset to the position", () => {
		const pose = entityPose(entity({}, { position: [1, 2, 3], offset: [0.5, -1, 2] }));

		expect(pose.position).toEqual([1.5, 1, 5]);
	});

	it("reads a uniform scale, clamped to 0..8", () => {
		expect(entityPose(entity({}, {})).scale).toBe(1);
		expect(entityPose(entity({}, { scale: 0.25 })).scale).toBe(0.25);
		expect(entityPose(entity({}, { scale: -3 })).scale).toBe(0);
		expect(entityPose(entity({}, { scale: 100 })).scale).toBe(8);
	});

	it("rotates around the spin axis, defaulting to y", () => {
		expect(entityPose(entity({}, { angle: Math.PI })).rotation).toEqual([0, Math.PI, 0]);
		expect(entityPose(entity({}, { angle: 1, spinAxis: "x" })).rotation).toEqual([1, 0, 0]);
		expect(entityPose(entity({}, { angle: 2, spinAxis: "z" })).rotation).toEqual([0, 0, 2]);
	});

	it("degrades a malformed state to the origin", () => {
		expect(entityPose(entity({}, { position: "nowhere", angle: "fast", scale: "big" }))).toEqual({
			position: [0, 0, 0],
			rotation: [0, 0, 0],
			scale: 1
		});
	});

	it("leaves the board-local position unrotated whatever the board yaw", () => {
		const previousYaw = storeTableSpin.boardRotationY;
		storeTableSpin.boardRotationY = Math.PI / 2;
		try {
			const pose = entityPose(entity({}, { position: [1, 0, 0], offset: [0, 1, 0] }));
			// Scene3D mounts EntityLayer inside the rotating board group, so the
			// yaw belongs to the parent. Folding it in here would apply it twice.
			expect(pose.position).toEqual([1, 1, 0]);
		} finally {
			storeTableSpin.boardRotationY = previousYaw;
		}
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
