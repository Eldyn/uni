import { describe, it, expect } from "vitest";
import { CardRegistry } from "$components/game/animation/cardRegistry.svelte";
import { createDefaultFlightPose } from "$components/game/animation/renderContext";

const BLUE_FOUR = { type: "blue", value: "4", members: {}, properties: {} };

function seed(registry: CardRegistry) {
	return registry.ensureEntry("1", createDefaultFlightPose({ x: 0 }), BLUE_FOUR);
}

describe("card registry caches", () => {
	it("reuses one metadata object per card while the values hold", () => {
		const registry = new CardRegistry();
		const first = registry.cardMetaFor("1", BLUE_FOUR);
		expect(registry.cardMetaFor("1", { ...BLUE_FOUR })).toBe(first);

		const changed = registry.cardMetaFor("1", { ...BLUE_FOUR, value: "9" });
		expect(changed).not.toBe(first);
		expect(changed.value).toBe("9");
	});

	it("drops the cached metadata when the entry retires", () => {
		const registry = new CardRegistry();
		const first = registry.cardMetaFor("1", BLUE_FOUR);
		seed(registry);
		registry.removeEntry("1");
		expect(registry.cardMetaFor("1", BLUE_FOUR)).not.toBe(first);
	});

	it("keeps one action bundle per card and rebuilds it after a retire", () => {
		const registry = new CardRegistry();
		seed(registry);
		const actions = registry.handleFor("1")!.actions;
		expect(registry.handleFor("1")!.actions).toBe(actions);
		expect(typeof actions.inspect).toBe("function");
		expect(typeof actions.press).toBe("function");

		registry.removeEntry("1");
		seed(registry);
		expect(registry.handleFor("1")!.actions).not.toBe(actions);
	});
});
