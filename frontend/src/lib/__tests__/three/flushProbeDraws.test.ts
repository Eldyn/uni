import { afterEach, describe, expect, it, vi } from "vitest";
import {
	attachFlushProbeRenderer,
	disableFlushProbe,
	enableFlushProbe,
	flushProbeCounts,
	flushProbeEnabled,
	flushProbeFrame,
	recordFlushDraws,
	restoreFlushProbeRenderer,
	resetFlushProbe,
	type FlushDraw,
	type ProbeRenderer
} from "$components/game/animation/flushProbe";

class Texture {}

function draw(materialId: number, cardId?: string, map?: object): FlushDraw {
	return { cardId, materialId, map };
}

interface StubDraw {
	material: { id: number; map?: object };
	object: object;
	target?: object;
}

function stubRenderer() {
	const mainTarget = {};
	const draws: StubDraw[] = [];
	const originalDraw = vi.fn(() => undefined);
	const originalRender = vi.fn(function (this: {
		target: object;
		renderBufferDirect: (...args: unknown[]) => unknown;
	}) {
		for (const item of draws) {
			this.target = item.target ?? mainTarget;
			this.renderBufferDirect(null, null, null, item.material, item.object, null);
		}
	});
	const renderer = {
		target: mainTarget as object,
		getRenderTarget: function (this: { target: object }) {
			return this.target;
		},
		render: originalRender,
		renderBufferDirect: originalDraw
	} as unknown as ProbeRenderer;
	return { renderer, originalDraw, originalRender, draws, mainTarget };
}

afterEach(() => disableFlushProbe());

describe("flush probe draw counts", () => {
	it("counts a draw sequence in call order without sorting it", () => {
		enableFlushProbe();
		resetFlushProbe();

		const texture = new Texture();
		const shared = [0, 1, 2, 3].map((index) => draw(10, String(index + 1), texture));
		expect(recordFlushDraws(shared)).toEqual({
			draws: 4,
			materialIdTransitions: 0,
			distinctMaterials: 1,
			distinctMaps: 1,
			otherDraws: 0
		});
		expect(flushProbeCounts()).toEqual({ distinctMaterials: 1, distinctMaps: 1 });

		resetFlushProbe();
		const mixed = [
			draw(1, "1", texture),
			draw(2, "2", texture),
			draw(1, "3", texture),
			draw(2, "4", texture),
			draw(3, undefined, new Texture())
		];
		expect(recordFlushDraws(mixed)).toEqual({
			draws: 5,
			materialIdTransitions: 4,
			distinctMaterials: 3,
			distinctMaps: 2,
			otherDraws: 1
		});
		expect(flushProbeCounts()).toEqual({
			materialIdTransitions: 4,
			distinctMaterials: 3,
			distinctMaps: 2,
			"cardMaterialSwitches:2": 1,
			"cardMaterialSwitches:3": 1,
			"cardMaterialSwitches:4": 1,
			"cardMaterialSwitches:other": 1
		});
	});

	it("records nothing while disabled", () => {
		const draws = [draw(1, "1"), draw(2, "2")];
		expect(recordFlushDraws(draws)).toBeNull();
		expect(flushProbeCounts()).toEqual({});
		expect(flushProbeFrame()).toBeNull();

		enableFlushProbe();
		expect(recordFlushDraws(draws)).toBeNull();
		expect(flushProbeCounts()).toEqual({});
		expect(flushProbeFrame()).toBeNull();
	});

	it("records one frame per render, excluding other render targets", () => {
		const { renderer, originalDraw, originalRender, draws, mainTarget } = stubRenderer();
		const texture = new Texture();
		enableFlushProbe();
		resetFlushProbe();
		attachFlushProbeRenderer(renderer);
		expect(renderer.render).not.toBe(originalRender);
		expect(renderer.renderBufferDirect).not.toBe(originalDraw);

		draws.push(
			{ material: { id: 1, map: texture }, object: { userData: { cardId: "1" } } },
			{ material: { id: 2, map: texture }, object: { parent: { userData: { cardId: "2" } } } }
		);
		renderer.render();
		expect(flushProbeFrame()).toEqual({
			draws: 2,
			materialIdTransitions: 1,
			distinctMaterials: 2,
			distinctMaps: 1,
			otherDraws: 0
		});

		draws.length = 0;
		draws.push(
			{ material: { id: 5, map: texture }, object: { userData: { cardId: "3" } } },
			{ material: { id: 99, map: texture }, object: {}, target: {} },
			{ material: { id: 5, map: texture }, object: { userData: { cardId: "4" } } }
		);
		renderer.render();
		expect(mainTarget).toBeDefined();
		expect(originalDraw).toHaveBeenCalledTimes(5);
		// No transition from the previous frame's id 2, and no shadow draw.
		expect(flushProbeFrame()).toEqual({
			draws: 2,
			materialIdTransitions: 0,
			distinctMaterials: 1,
			distinctMaps: 1,
			otherDraws: 0
		});
		expect(flushProbeCounts()).toEqual({
			materialIdTransitions: 1,
			distinctMaterials: 3,
			distinctMaps: 2,
			"cardMaterialSwitches:2": 1
		});

		restoreFlushProbeRenderer();
		expect(renderer.render).toBe(originalRender);
		expect(renderer.renderBufferDirect).toBe(originalDraw);
		expect(flushProbeEnabled()).toBe(true);
		expect(flushProbeCounts()["materialIdTransitions"]).toBe(1);
	});

	it("detaches the old renderer on a second attach", () => {
		const first = stubRenderer();
		const second = stubRenderer();
		enableFlushProbe();
		resetFlushProbe();
		attachFlushProbeRenderer(first.renderer);
		attachFlushProbeRenderer(second.renderer);
		expect(first.renderer.renderBufferDirect).toBe(first.originalDraw);
		expect(first.renderer.render).toBe(first.originalRender);
		expect(second.renderer.renderBufferDirect).not.toBe(second.originalDraw);
		expect(second.renderer.render).not.toBe(second.originalRender);

		const texture = new Texture();
		second.draws.push({
			material: { id: 7, map: texture },
			object: { userData: { cardId: "1" } }
		});
		second.renderer.render();
		expect(flushProbeFrame()).toEqual({
			draws: 1,
			materialIdTransitions: 0,
			distinctMaterials: 1,
			distinctMaps: 1,
			otherDraws: 0
		});

		disableFlushProbe();
		expect(second.renderer.renderBufferDirect).toBe(second.originalDraw);
		expect(second.renderer.render).toBe(second.originalRender);
	});
});
