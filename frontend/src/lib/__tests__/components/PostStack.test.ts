// PostStack.svelte owns the board render: it builds the composer when the
// device is capable (not the low tier, not reduced motion) and otherwise falls
// back to the plain renderer. Threlte and postStack are mocked (no WebGL), and
// the captured `useTask` callbacks are driven by hand. The store gates are
// exercised through the real `storePresentation` / `storeWebglCapability`.

import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";

const threlte = vi.hoisted(() => {
	const invalidate = vi.fn();
	return {
		ctx: {
			renderer: { render: vi.fn(), getPixelRatio: vi.fn(() => 1) },
			scene: { isScene: true },
			camera: { current: { isCamera: true } },
			size: { current: { width: 800, height: 600 } },
			renderStage: { kind: "render" },
			mainStage: { kind: "main" },
			invalidate
		}
	};
});

const screenEffect = vi.hoisted(() => ({
	storeScreenEffect: {
		activeCount: 0,
		values: { vignette: 0, chromatic: 0, grain: 0, blur: 0 },
		clear: vi.fn(),
		sync: vi.fn()
	}
}));

const affliction = vi.hoisted(() => ({ screenEffects: [] as unknown[] }));

const postStack = vi.hoisted(() => {
	const instances: ReturnType<typeof createStack>[] = [];
	function createStack() {
		return {
			composer: { render: vi.fn() },
			render: vi.fn(),
			setSize: vi.fn(),
			setCamera: vi.fn(),
			setValues: vi.fn(),
			warm: vi.fn(),
			dispose: vi.fn()
		};
	}
	const createPostStack = vi.fn(() => {
		const stack = createStack();
		instances.push(stack);
		return stack;
	});
	return { instances, createPostStack };
});

vi.mock("@threlte/core", () => ({
	useTask: vi.fn(),
	useThrelte: () => threlte.ctx
}));

vi.mock("$components/game/three/post/postStack", () => ({
	createPostStack: postStack.createPostStack
}));

vi.mock("$stores/screenEffect.svelte", () => ({
	storeScreenEffect: screenEffect.storeScreenEffect
}));

vi.mock("$stores/affliction.svelte", () => ({
	storeAffliction: affliction
}));

import { flushSync } from "svelte";
import { render, cleanup } from "@testing-library/svelte";
import { useTask } from "@threlte/core";
import PostStack from "$components/game/three/post/PostStack.svelte";
import { createPostStack } from "$components/game/three/post/postStack";
import { storePresentation } from "$stores/presentation.svelte";
import { storeWebglCapability } from "$stores/webglCapability.svelte";
import { storeRenderSettings } from "$stores/renderSettings.svelte";
import { SCREEN_EFFECT_DEFAULTS } from "$components/game/three/post/screenEffect";

function taskFor(stage: unknown): (delta: number) => void {
	const call = vi.mocked(useTask).mock.calls.find(([, options]) => options?.stage === stage);
	if (!call) throw new Error(`no useTask registered for stage ${JSON.stringify(stage)}`);
	return call[0] as (delta: number) => void;
}

beforeEach(() => {
	vi.mocked(useTask).mockClear();
	postStack.createPostStack.mockClear();
	postStack.instances.length = 0;
	threlte.ctx.invalidate.mockClear();
	threlte.ctx.renderer.render.mockClear();
	threlte.ctx.renderer.getPixelRatio.mockReturnValue(1);
	threlte.ctx.camera.current = { isCamera: true };
	threlte.ctx.size.current = { width: 800, height: 600 };
	screenEffect.storeScreenEffect.activeCount = 0;
	screenEffect.storeScreenEffect.values = { vignette: 0, chromatic: 0, grain: 0, blur: 0 };
	screenEffect.storeScreenEffect.clear.mockClear();
	screenEffect.storeScreenEffect.sync.mockClear();
	affliction.screenEffects = [];
	storeRenderSettings.screenEffects = true;
	storePresentation.quality = "high";
	storeWebglCapability.reducedMotion = false;
});

afterEach(() => {
	cleanup();
	storeRenderSettings.screenEffects = true;
	storePresentation.quality = "auto";
	storeWebglCapability.reducedMotion = false;
});

describe("PostStack", () => {
	it("builds the composer when capable, warms, and renders through it", () => {
		render(PostStack);
		flushSync();

		expect(createPostStack).toHaveBeenCalledTimes(1);
		expect(createPostStack).toHaveBeenCalledWith(
			threlte.ctx.renderer,
			threlte.ctx.scene,
			threlte.ctx.camera.current
		);
		const stack = postStack.instances[0];
		expect(stack.warm).toHaveBeenCalled();
		expect(threlte.ctx.invalidate).toHaveBeenCalled();

		const renderTask = taskFor(threlte.ctx.renderStage);
		renderTask(0.016);

		expect(stack.setCamera).toHaveBeenCalledWith(threlte.ctx.camera.current);
		expect(stack.setValues).toHaveBeenCalledWith(screenEffect.storeScreenEffect.values);
		expect(stack.setSize).toHaveBeenCalledWith(800, 600);
		expect(stack.render).toHaveBeenCalledWith(0.016);
		expect(threlte.ctx.renderer.render).not.toHaveBeenCalled();
	});

	it("only calls setSize when the measured size changed", () => {
		render(PostStack);
		flushSync();
		const stack = postStack.instances[0];
		const renderTask = taskFor(threlte.ctx.renderStage);

		renderTask(0.016);
		expect(stack.setSize).toHaveBeenCalledTimes(1);

		renderTask(0.016);
		expect(stack.setSize).toHaveBeenCalledTimes(1);

		threlte.ctx.size.current = { width: 1024, height: 768 };
		renderTask(0.016);
		expect(stack.setSize).toHaveBeenCalledTimes(2);
		expect(stack.setSize).toHaveBeenLastCalledWith(1024, 768);
	});

	it("re-sizes the composer when the drawing-buffer scale changes", () => {
		render(PostStack);
		flushSync();
		const stack = postStack.instances[0];
		const renderTask = taskFor(threlte.ctx.renderStage);

		renderTask(0.016);
		expect(stack.setSize).toHaveBeenCalledTimes(1);

		threlte.ctx.renderer.getPixelRatio.mockReturnValue(2);
		renderTask(0.016);
		expect(stack.setSize).toHaveBeenCalledTimes(2);
		expect(stack.setSize).toHaveBeenLastCalledWith(800, 600);
	});

	it("falls back to the plain renderer on the low tier without building a composer", () => {
		storePresentation.quality = "low";
		render(PostStack);
		flushSync();

		expect(createPostStack).not.toHaveBeenCalled();
		expect(postStack.instances).toHaveLength(0);

		const renderTask = taskFor(threlte.ctx.renderStage);
		renderTask(0.016);
		expect(threlte.ctx.renderer.render).toHaveBeenCalledWith(
			threlte.ctx.scene,
			threlte.ctx.camera.current
		);
	});

	it("invalidates while effects are live and once more after they end", () => {
		render(PostStack);
		flushSync();
		// Drop the mount-time invalidate so only the task's calls are counted.
		threlte.ctx.invalidate.mockClear();

		const invalidator = taskFor(threlte.ctx.mainStage);

		invalidator(0.016);
		expect(threlte.ctx.invalidate).not.toHaveBeenCalled();

		screenEffect.storeScreenEffect.activeCount = 2;
		invalidator(0.016);
		expect(threlte.ctx.invalidate).toHaveBeenCalledTimes(1);

		// The first idle frame still renders, so the cleared stack replaces the
		// last effect frame; the frame after that stays on demand.
		screenEffect.storeScreenEffect.activeCount = 0;
		invalidator(0.016);
		expect(threlte.ctx.invalidate).toHaveBeenCalledTimes(2);
		invalidator(0.016);
		expect(threlte.ctx.invalidate).toHaveBeenCalledTimes(2);
	});

	it("invalidates through a gate close while effects are still live", () => {
		render(PostStack);
		flushSync();
		threlte.ctx.invalidate.mockClear();
		const invalidator = taskFor(threlte.ctx.mainStage);

		screenEffect.storeScreenEffect.activeCount = 2;
		invalidator(0.016);
		expect(threlte.ctx.invalidate).toHaveBeenCalledTimes(1);

		storeRenderSettings.screenEffects = false;
		invalidator(0.016);
		expect(threlte.ctx.invalidate).toHaveBeenCalledTimes(2);
		invalidator(0.016);
		expect(threlte.ctx.invalidate).toHaveBeenCalledTimes(2);
	});

	it("disposes the stack when the gate closes and rebuilds it when it reopens", () => {
		render(PostStack);
		flushSync();
		expect(createPostStack).toHaveBeenCalledTimes(1);

		threlte.ctx.invalidate.mockClear();
		storePresentation.quality = "low";
		flushSync();
		expect(postStack.instances[0].dispose).toHaveBeenCalledTimes(1);
		// The plain renderer must redraw the frame the composer last owned.
		expect(threlte.ctx.invalidate).toHaveBeenCalled();

		storePresentation.quality = "high";
		flushSync();
		expect(createPostStack).toHaveBeenCalledTimes(2);
		expect(postStack.instances).toHaveLength(2);
	});

	it("disposes the stack on unmount", () => {
		const { unmount } = render(PostStack);
		flushSync();
		const stack = postStack.instances[0];

		unmount();
		expect(stack.dispose).toHaveBeenCalled();
	});
});

describe("affliction bridge", () => {
	it("syncs the composed screen effects while the gate is open", () => {
		affliction.screenEffects = [
			{ kind: "screen.effect", effect: "vignette", intensity: 0.7, duration: 2 }
		];
		render(PostStack);
		flushSync();

		expect(screenEffect.storeScreenEffect.sync).toHaveBeenCalledWith("affliction", [
			{ kind: "vignette", intensity: 0.7, duration: 2 }
		]);
	});

	it("skips unknown kinds with one warning and keeps the known ones", () => {
		const warn = vi.spyOn(console, "warn").mockImplementation(() => {});
		affliction.screenEffects = [
			{ kind: "screen.effect", effect: "warp" },
			{ kind: "screen.effect", effect: "grain" }
		];
		render(PostStack);
		flushSync();

		expect(screenEffect.storeScreenEffect.sync).toHaveBeenCalledWith("affliction", [
			{
				kind: "grain",
				intensity: SCREEN_EFFECT_DEFAULTS.grain.intensity,
				duration: SCREEN_EFFECT_DEFAULTS.grain.duration
			}
		]);
		expect(warn).toHaveBeenCalledTimes(1);
		warn.mockRestore();
	});

	it("clears only the affliction source when the screen-effect gate closes", () => {
		render(PostStack);
		flushSync();
		screenEffect.storeScreenEffect.clear.mockClear();
		screenEffect.storeScreenEffect.sync.mockClear();

		storeRenderSettings.screenEffects = false;
		flushSync();

		expect(screenEffect.storeScreenEffect.clear).toHaveBeenCalledWith("affliction");
		expect(screenEffect.storeScreenEffect.sync).not.toHaveBeenCalled();
	});

	it("clears the affliction source on unmount", () => {
		const { unmount } = render(PostStack);
		flushSync();
		screenEffect.storeScreenEffect.clear.mockClear();

		unmount();

		expect(screenEffect.storeScreenEffect.clear).toHaveBeenCalledWith("affliction");
	});
});
