import { describe, it, expect } from "vitest";
import { createCardRegistry } from "$components/game/animation/cardRegistry.svelte";
import { EntityRuntime } from "$components/game/entity/entityRuntime.svelte";
import type { AnimationBeat } from "$components/game/animation/types";
import { entityVisual } from "$components/game/entity/entityVisual";

/**
 * acceptance: the client-side dice chain, driven through the IR player.
 *
 * `mods/test/rules/dice_roll.json` is the server-side `roll_table` chain that
 * binds `$last_outcome` and emits `outcome_rolled` (tested in
 * `tests/unit/entities_presentations_test.cpp`); no backend IR emitter exists in
 * so this test drives the equivalent IR beat directly and asserts the
 * entity lifecycle, the `outcome.resolver` selection and the clip override the
 * chain describes.
 *
 * The `dice` components mirror `mods/test/entities/dice.json` (movement.arc,
 * motion.spin and audio.sound are dropped for a deterministic, anchor-free unit
 * replay; the model URL and hash are the shipped fixture values, the resolver
 * keys and ttl are verbatim).
 */
const DICE_COMPONENTS = {
	"visual.model": {
		model: "dice",
		animation: "tumble",
		size: 0.4,
		url: "/assets/test/dice/model/high/f39a81e9848efd9c",
		hash: "f39a81e9848efd9c9aa655bd66e6b7f54baccd2afd29f5d7740a95edaa204d27"
	},
	"movement.static": {},
	"motion.spin": { axis: "y", turns: 3, hz: 1.0 },
	"outcome.resolver": {
		"test:six": { animation: "land_6", sound: "clack" },
		"*": {}
	},
	"lifetime.ttl": { seconds: 3.0 }
};

const anchor = (): [number, number, number] => [0, 0, 0];

function spawnDiceBeat(key: string): AnimationBeat {
	return [
		{
			op: "spawnEntity",
			target: "entity:dice",
			payload: { entity: "dice", as: "dice", outcome: key }
		}
	];
}

async function playDice(registry: ReturnType<typeof createCardRegistry>, key: string) {
	await registry.enqueue([spawnDiceBeat(key)], anchor);
}

describe("dice acceptance: spawn → systems tick → ttl → despawn", () => {
	it("resolves the exact `test:six` descriptor for a forced outcome", async () => {
		const runtime = new EntityRuntime();
		const registry = createCardRegistry(runtime);
		runtime.define("dice", { components: DICE_COMPONENTS });

		await playDice(registry, "test:six");

		const dice = runtime.resolve("entity:dice");
		expect(dice).toBeDefined();
		expect(entityVisual(dice!)).toMatchObject({ kind: "model", animation: "land_6" });
		expect(dice?.state.outcome).toEqual({ animation: "land_6", sound: "clack" });
		expect(dice?.state.outcomeKey).toBe("test:six");
		expect(runtime.liveCount).toBe(1);

		// The systems tick: motion.spin advances the entity's angle.
		runtime.tick(0.5);
		expect(runtime.resolve("entity:dice")?.state.angle).toBeGreaterThan(0);

		// lifetime.ttl expires at 3s and the runtime despawns it.
		runtime.tick(3.0);
		expect(runtime.liveCount).toBe(0);
		expect(runtime.resolve("entity:dice")).toBeUndefined();
	});

	it("advances and despawns when one frame delta drives both the registry and the runtime", async () => {
		const runtime = new EntityRuntime();
		const registry = createCardRegistry(runtime);
		runtime.define("dice", { components: DICE_COMPONENTS });

		await playDice(registry, "test:six");
		expect(runtime.liveCount).toBe(1);

		// Mirrors AllCards3D's useTask: the same frame delta ticks the registry
		// (card pose composition) and the shared entity runtime (motion + ttl).
		const driveFrame = (delta: number) => {
			registry.tick(delta);
			registry.entityRuntime.tick(delta);
		};

		driveFrame(0.5);
		expect(runtime.resolve("entity:dice")?.state.angle).toBeGreaterThan(0);

		driveFrame(3.0);
		expect(runtime.liveCount).toBe(0);
		expect(runtime.resolve("entity:dice")).toBeUndefined();
	});

	it("falls back to the `*` descriptor for an uncovered key", async () => {
		const runtime = new EntityRuntime();
		const registry = createCardRegistry(runtime);
		runtime.define("dice", { components: DICE_COMPONENTS });

		await playDice(registry, "test:rare");

		expect(runtime.resolve("entity:dice")?.state.outcome).toEqual({});
		expect(entityVisual(runtime.resolve("entity:dice")!)).toMatchObject({
			kind: "model",
			animation: "tumble"
		});
	});

	it("records the key even when no descriptor resolves (tolerant miss)", async () => {
		const runtime = new EntityRuntime();
		const registry = createCardRegistry(runtime);
		runtime.define("dice", {
			components: { ...DICE_COMPONENTS, "outcome.resolver": { "test:six": {} } }
		});

		await playDice(registry, "test:uncovered");

		const dice = runtime.resolve("entity:dice");
		expect(dice).toBeDefined();
		expect(dice?.state.outcome).toBeUndefined();
		expect(dice?.state.outcomeKey).toBe("test:uncovered");
	});

	it("spawns without an outcome key when the IR step carries none", async () => {
		const runtime = new EntityRuntime();
		const registry = createCardRegistry(runtime);
		runtime.define("dice", { components: DICE_COMPONENTS });

		await registry.enqueue(
			[[{ op: "spawnEntity", target: "entity:dice", payload: { entity: "dice", as: "dice" } }]],
			anchor
		);

		expect(runtime.resolve("entity:dice")?.state.outcome).toBeUndefined();
		expect(runtime.liveCount).toBe(1);
	});
});
