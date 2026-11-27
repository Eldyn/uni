// A tall discard pile compresses its step below a card's fixed 0.007 border,
// so the border used to draw through the face of the card above. The pile must
// publish a layer factor derived from its current step for every pile card.

import { describe, it, expect, vi, afterEach } from "vitest";
import { gsap } from "gsap";
import { tick } from "svelte";
import MockThrelte from "./MockThrelte.svelte";

vi.mock("@threlte/core", () => ({
	T: new Proxy({}, { get: () => MockThrelte }),
	useTask: vi.fn()
}));

vi.mock("@threlte/extras", () => ({
	HTML: MockThrelte
}));

vi.mock("$components/game/three/textures", () => ({
	loadTexture: vi.fn(() => new Promise(() => {}))
}));

import { render, cleanup } from "@testing-library/svelte";
import DiscardPile3D from "$components/game/three/DiscardPile3D.svelte";
import { computeSceneGeometry } from "$components/game/layout/sceneGeometry";
import { CardRegistry, CARD_REGISTRY_KEY } from "$components/game/animation/cardRegistry.svelte";
import {
	cardLayerDepthFactor,
	discardEntryFor,
	discardStepFor
} from "$components/game/layout/discardPile";
import { storeMatchIntro } from "$stores/matchIntro.svelte";
import type { Card } from "$stores/game.svelte";

const placement = computeSceneGeometry(
	{ width: 1920, height: 1080, orientation: "landscape" },
	2
).placement;

function historyOf(size: number) {
	return Array.from({ length: size }, (_, i) =>
		discardEntryFor({ id: 100 + i, type: "red", value: "5" } as Card, i)
	);
}

async function publishedFactor(size: number): Promise<number | undefined> {
	const registry = new CardRegistry();
	const decoration = vi.spyOn(registry, "setDecoration");
	const context = new Map<any, any>([[CARD_REGISTRY_KEY, registry]]);
	render(DiscardPile3D, {
		props: { history: historyOf(size), placement },
		context
	});
	await tick();
	await tick();

	expect(decoration).toHaveBeenCalledTimes(size);
	const factors = decoration.mock.calls.map(([, value]) => value?.layerDepthFactor);
	expect(new Set(factors).size).toBe(1);
	return factors[0];
}

describe("DiscardPile3D layer depth", () => {
	afterEach(() => {
		cleanup();
		gsap.globalTimeline.clear();
		storeMatchIntro.end();
	});

	it("keeps full layer offsets while the pile step is comfortable", async () => {
		expect(await publishedFactor(2)).toBe(1);
	});

	it("publishes the compressed factor for every card of a tall pile", async () => {
		const size = 120;
		const expected = cardLayerDepthFactor(discardStepFor(size));
		expect(expected).toBeLessThan(1);
		expect(await publishedFactor(size)).toBeCloseTo(expected);
	});
});
