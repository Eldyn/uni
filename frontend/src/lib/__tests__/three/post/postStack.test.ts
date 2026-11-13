// postStack.ts builds the EffectComposer and drives one pass per screen-effect
// kind. No WebGL: `postprocessing` is mocked end to end (never a real
// EffectComposer / WebGLRenderer). The tests pin the pass layout and order, the
// all-disabled initial state, value application + enable/disable, the
// unchanged-value short circuit, size/camera propagation, the warm() render
// sequence, and idempotent dispose.

import { beforeEach, describe, expect, it, vi } from "vitest";

const mocks = vi.hoisted(() => {
	const instances = {
		composer: [] as MockComposer[],
		renderPass: [] as MockRenderPass[],
		effectPass: [] as MockEffectPass[],
		kawaseBlur: [] as MockKawaseBlurPass[],
		vignette: [] as MockVignetteEffect[],
		chromatic: [] as MockChromaticEffect[],
		noise: [] as MockNoiseEffect[]
	};

	// eslint-disable-next-line @typescript-eslint/no-explicit-any
	type Any = any;

	class MockPass {
		_enabled = true;
		enabledWrites = 0;
		renderToScreen = false;
		get enabled() {
			return this._enabled;
		}
		set enabled(value: boolean) {
			this._enabled = value;
			this.enabledWrites += 1;
		}
		dispose = vi.fn();
	}

	// INFO: mirrors postprocessing's EffectComposer: with autoRenderToScreen
	// on, addPass hands renderToScreen to the last ADDED pass, whether or not
	// that pass is enabled. A render whose last enabled pass does not draw to
	// the screen leaves the canvas untouched.
	class MockComposer {
		passes: MockPass[] = [];
		renderer: Any;
		autoRenderToScreen = true;
		renderCalls: { delta: number; enabled: boolean[]; toScreen: boolean[] }[] = [];
		render = vi.fn((delta: number) => {
			this.renderCalls.push({
				delta,
				enabled: this.passes.map((pass) => pass.enabled),
				toScreen: this.passes.map((pass) => pass.enabled && pass.renderToScreen)
			});
		});
		setSize = vi.fn();
		setMainCamera = vi.fn();
		dispose = vi.fn(() => {
			for (const pass of this.passes) pass.dispose();
			this.passes = [];
		});
		constructor(renderer: Any) {
			this.renderer = renderer;
			instances.composer.push(this);
		}
		addPass(pass: MockPass) {
			if (this.autoRenderToScreen) {
				const previous = this.passes[this.passes.length - 1];
				if (previous) previous.renderToScreen = false;
				if (pass.renderToScreen) this.autoRenderToScreen = false;
			}
			this.passes.push(pass);
			if (this.autoRenderToScreen) pass.renderToScreen = true;
		}
	}

	class MockRenderPass extends MockPass {
		scene: Any;
		camera: Any;
		constructor(scene: Any, camera: Any) {
			super();
			this.scene = scene;
			this.camera = camera;
			instances.renderPass.push(this);
		}
	}

	class MockVignetteEffect {
		_darkness: number;
		dispose = vi.fn();
		constructor(options: { darkness?: number }) {
			this._darkness = options.darkness ?? 0;
			instances.vignette.push(this);
		}
		get darkness() {
			return this._darkness;
		}
		set darkness(value: number) {
			this._darkness = value;
		}
	}

	class MockChromaticEffect {
		offset: { x: number; y: number; set: ReturnType<typeof vi.fn> };
		dispose = vi.fn();
		constructor(options: { offset?: { x: number; y: number } }) {
			const effect = this;
			this.offset = {
				x: options.offset?.x ?? 0,
				y: options.offset?.y ?? 0,
				set: vi.fn((x: number, y: number) => {
					effect.offset.x = x;
					effect.offset.y = y;
				})
			};
			instances.chromatic.push(this);
		}
	}

	class MockNoiseEffect {
		blendFunction: number;
		premultiply: boolean;
		blendMode: { opacity: { value: number } };
		dispose = vi.fn();
		constructor(options: { blendFunction?: number; premultiply?: boolean }) {
			this.blendFunction = options.blendFunction ?? 0;
			this.premultiply = options.premultiply ?? false;
			this.blendMode = { opacity: { value: 0 } };
			instances.noise.push(this);
		}
	}

	class MockEffectPass extends MockPass {
		camera: Any;
		effect: Any;
		constructor(camera: Any, effect: Any) {
			super();
			this.camera = camera;
			this.effect = effect;
			this.dispose = vi.fn(() => effect.dispose());
			instances.effectPass.push(this);
		}
		set mainCamera(camera: Any) {
			this.camera = camera;
		}
	}

	class MockKawaseBlurPass extends MockPass {
		_kernelSize: number;
		constructor(options: { kernelSize?: number }) {
			super();
			this._kernelSize = options.kernelSize ?? 0;
			instances.kawaseBlur.push(this);
		}
		get kernelSize() {
			return this._kernelSize;
		}
		set kernelSize(value: number) {
			this._kernelSize = value;
		}
	}

	function reset() {
		for (const list of Object.values(instances)) list.length = 0;
	}

	return {
		instances,
		reset,
		MockComposer,
		MockRenderPass,
		MockVignetteEffect,
		MockChromaticEffect,
		MockNoiseEffect,
		MockEffectPass,
		MockKawaseBlurPass
	};
});

vi.mock("postprocessing", () => ({
	BlendFunction: { OVERLAY: 10, NORMAL: 0, SCREEN: 1 },
	KernelSize: { VERY_SMALL: 0, SMALL: 1, MEDIUM: 2, LARGE: 3, VERY_LARGE: 4, HUGE: 5 },
	EffectComposer: mocks.MockComposer,
	RenderPass: mocks.MockRenderPass,
	EffectPass: mocks.MockEffectPass,
	KawaseBlurPass: mocks.MockKawaseBlurPass,
	VignetteEffect: mocks.MockVignetteEffect,
	ChromaticAberrationEffect: mocks.MockChromaticEffect,
	NoiseEffect: mocks.MockNoiseEffect
}));

import { createPostStack, type ScreenEffectValues } from "$components/game/three/post/postStack";

const renderer = {} as never;
const scene = { name: "scene" } as never;
const camera = { name: "camera" } as never;

function zeroValues(): ScreenEffectValues {
	return { vignette: 0, chromatic: 0, grain: 0, blur: 0 };
}

beforeEach(() => {
	mocks.reset();
	vi.clearAllMocks();
});

describe("createPostStack pass layout", () => {
	it("adds one RenderPass then one pass per kind in SCREEN_EFFECT_KINDS order", () => {
		const stack = createPostStack(renderer, scene, camera);
		const composer = mocks.instances.composer[0];

		expect(composer.passes).toHaveLength(5);
		expect(composer.passes[0]).toBe(mocks.instances.renderPass[0]);
		expect(composer.passes[1]).toBe(mocks.instances.effectPass[0]);
		expect(composer.passes[2]).toBe(mocks.instances.effectPass[1]);
		expect(composer.passes[3]).toBe(mocks.instances.effectPass[2]);
		expect(composer.passes[4]).toBe(mocks.instances.kawaseBlur[0]);
		// The render pass binds the real scene + camera.
		expect(mocks.instances.renderPass[0].scene).toBe(scene);
		expect(mocks.instances.renderPass[0].camera).toBe(camera);

		// Each EffectPass carries exactly one effect, in kind order.
		expect(mocks.instances.effectPass[0].effect).toBe(mocks.instances.vignette[0]);
		expect(mocks.instances.effectPass[1].effect).toBe(mocks.instances.chromatic[0]);
		expect(mocks.instances.effectPass[2].effect).toBe(mocks.instances.noise[0]);

		stack.dispose();
	});

	it("builds every effect with its fixed initial parameters", () => {
		createPostStack(renderer, scene, camera);

		expect(mocks.instances.vignette[0].darkness).toBe(0);
		const chromaticOffset = mocks.instances.chromatic[0].offset;
		expect(chromaticOffset.x).toBe(0);
		expect(chromaticOffset.y).toBe(0);
		const noise = mocks.instances.noise[0];
		expect(noise.blendFunction).toBe(10); // BlendFunction.OVERLAY
		expect(noise.premultiply).toBe(true);
		expect(mocks.instances.kawaseBlur[0].kernelSize).toBe(0); // KernelSize.VERY_SMALL
	});

	it("leaves every effect pass disabled and the render pass enabled", () => {
		const stack = createPostStack(renderer, scene, camera);
		const composer = mocks.instances.composer[0];

		expect(composer.passes[0].enabled).toBe(true); // RenderPass
		for (const pass of composer.passes.slice(1)) {
			expect(pass.enabled).toBe(false);
		}
		stack.dispose();
	});
});

describe("createPostStack value application", () => {
	it("maps each kind onto its effect and flips enabled with the intensity", () => {
		const stack = createPostStack(renderer, scene, camera);
		const composer = mocks.instances.composer[0];

		stack.setValues({ vignette: 0.6, chromatic: 0.35, grain: 0.25, blur: 0.5 });

		// vignette -> darkness
		expect(mocks.instances.vignette[0].darkness).toBeCloseTo(0.6, 5);
		// chromatic -> opposed offsets (0.004 * intensity, sign-flipped y)
		expect(mocks.instances.chromatic[0].offset.x).toBeCloseTo(0.0014, 5);
		expect(mocks.instances.chromatic[0].offset.y).toBeCloseTo(-0.0014, 5);
		expect(mocks.instances.chromatic[0].offset.set).toHaveBeenCalledTimes(1);
		// grain -> blendMode.opacity.value
		expect(mocks.instances.noise[0].blendMode.opacity.value).toBeCloseTo(0.25, 5);
		// blur -> kernelSize 9 mapped to KernelSize.VERY_LARGE (4)
		expect(mocks.instances.kawaseBlur[0].kernelSize).toBe(4);

		expect(composer.passes[1].enabled).toBe(true);
		expect(composer.passes[2].enabled).toBe(true);
		expect(composer.passes[3].enabled).toBe(true);
		expect(composer.passes[4].enabled).toBe(true);

		// Back to zero disables every pass and snaps every value to rest.
		stack.setValues(zeroValues());
		for (const pass of composer.passes.slice(1)) expect(pass.enabled).toBe(false);
		expect(mocks.instances.vignette[0].darkness).toBe(0);
		expect(mocks.instances.chromatic[0].offset.x).toBeCloseTo(0, 5);
		// effectPassParams("chromatic", 0) yields a negative zero y (0 * -0.004).
		expect(mocks.instances.chromatic[0].offset.y).toBeCloseTo(0, 5);
		expect(mocks.instances.noise[0].blendMode.opacity.value).toBe(0);
		expect(mocks.instances.kawaseBlur[0].kernelSize).toBe(0);

		stack.dispose();
	});

	it("short-circuits when the intensity is unchanged from the previous call", () => {
		const stack = createPostStack(renderer, scene, camera);
		const composer = mocks.instances.composer[0];
		const chromatic = mocks.instances.chromatic[0];

		// Creation flips each effect pass from its default enabled to disabled:
		// that is one write per pass before setValues ever runs.
		const vignetteBaseline = composer.passes[1].enabledWrites;
		const chromaticBaseline = composer.passes[2].enabledWrites;

		const values = { vignette: 0.6, chromatic: 0, grain: 0, blur: 0 };
		stack.setValues(values);
		// vignette changed (0 -> 0.6): one more write to enable it.
		expect(composer.passes[1].enabledWrites).toBe(vignetteBaseline + 1);
		// chromatic unchanged (0 -> 0): never written by setValues.
		expect(composer.passes[2].enabledWrites).toBe(chromaticBaseline);

		// A second identical record (identity-unstable but equal) is a no-op.
		stack.setValues({ ...values });
		expect(composer.passes[1].enabledWrites).toBe(vignetteBaseline + 1);
		expect(composer.passes[2].enabledWrites).toBe(chromaticBaseline);
		expect(chromatic.offset.set).not.toHaveBeenCalled();

		stack.dispose();
	});

	it("is safe to call twice, producing independent stacks", () => {
		const first = createPostStack(renderer, scene, camera);
		const second = createPostStack(renderer, scene, camera);

		expect(mocks.instances.composer).toHaveLength(2);
		expect(first.composer).not.toBe(second.composer);
		expect(mocks.instances.vignette).toHaveLength(2);
		expect(mocks.instances.kawaseBlur).toHaveLength(2);

		first.dispose();
		second.dispose();
	});
});

describe("createPostStack screen output", () => {
	/** The index of each enabled pass that draws to the canvas. */
	function screenPasses(composer: InstanceType<typeof mocks.MockComposer>): number[] {
		return composer.passes.flatMap((pass, index) =>
			pass.enabled && pass.renderToScreen ? [index] : []
		);
	}

	function lastEnabledIndex(composer: InstanceType<typeof mocks.MockComposer>): number {
		return composer.passes.map((pass) => pass.enabled).lastIndexOf(true);
	}

	// BUG: the idle stack drew the scene into an offscreen buffer only, so the
	// transparent canvas showed nothing and the equipped background covered
	// the table.
	it("draws the idle scene to the canvas through the render pass", () => {
		const stack = createPostStack(renderer, scene, camera);
		const composer = mocks.instances.composer[0];

		expect(screenPasses(composer)).toEqual([0]);

		stack.dispose();
	});

	it("keeps exactly the last enabled pass on the canvas as effects come and go", () => {
		const stack = createPostStack(renderer, scene, camera);
		const composer = mocks.instances.composer[0];
		const sequence: ScreenEffectValues[] = [
			{ vignette: 0.6, chromatic: 0, grain: 0, blur: 0 },
			{ vignette: 0.6, chromatic: 0, grain: 0.3, blur: 0 },
			{ vignette: 0.6, chromatic: 0.2, grain: 0.3, blur: 0.5 },
			{ vignette: 0, chromatic: 0.2, grain: 0, blur: 0 },
			zeroValues()
		];

		for (const values of sequence) {
			stack.setValues(values);
			expect(screenPasses(composer)).toEqual([lastEnabledIndex(composer)]);
		}
		expect(screenPasses(composer)).toEqual([0]);

		stack.dispose();
	});

	it("draws every warm-up frame to the canvas through its last enabled pass", () => {
		const stack = createPostStack(renderer, scene, camera);
		const composer = mocks.instances.composer[0];

		stack.warm();

		for (const call of composer.renderCalls) {
			expect(call.toScreen.filter(Boolean)).toHaveLength(1);
			expect(call.toScreen.lastIndexOf(true)).toBe(call.enabled.lastIndexOf(true));
		}
		expect(screenPasses(composer)).toEqual([0]);

		stack.dispose();
	});
});

describe("createPostStack size, camera and render propagation", () => {
	it("forwards setSize, setCamera and render to the composer", () => {
		const stack = createPostStack(renderer, scene, camera);
		const composer = mocks.instances.composer[0];

		stack.setSize(800, 600);
		expect(composer.setSize).toHaveBeenCalledWith(800, 600);

		const nextCamera = { name: "next" } as never;
		stack.setCamera(nextCamera);
		expect(composer.setMainCamera).toHaveBeenCalledWith(nextCamera);

		stack.render(0.016);
		expect(composer.render).toHaveBeenCalledWith(0.016);

		stack.dispose();
	});
});

describe("createPostStack warm", () => {
	it("renders each kind alone once, then a clean base frame, never leaving a pass enabled", () => {
		const stack = createPostStack(renderer, scene, camera);
		const composer = mocks.instances.composer[0];

		stack.warm();

		// RenderPass + 4 effect/blur passes, then the final clean frame.
		expect(composer.renderCalls).toHaveLength(5);
		for (const call of composer.renderCalls) expect(call.delta).toBe(0);

		// Each effect pass is enabled alone during its warm-up render; the final
		// render is the clean base frame (only the RenderPass enabled).
		expect(composer.renderCalls[0].enabled).toEqual([true, true, false, false, false]);
		expect(composer.renderCalls[1].enabled).toEqual([true, false, true, false, false]);
		expect(composer.renderCalls[2].enabled).toEqual([true, false, false, true, false]);
		expect(composer.renderCalls[3].enabled).toEqual([true, false, false, false, true]);
		expect(composer.renderCalls[4].enabled).toEqual([true, false, false, false, false]);

		// Warm-up leaves every pass back at its pre-warm state.
		for (const pass of composer.passes.slice(1)) expect(pass.enabled).toBe(false);

		stack.dispose();
	});

	it("warns and continues when a warm-up render fails, never throwing", () => {
		const warn = vi.spyOn(console, "warn").mockImplementation(() => {});
		const stack = createPostStack(renderer, scene, camera);
		const composer = mocks.instances.composer[0];
		composer.render.mockImplementationOnce(() => {
			throw new Error("compile failed");
		});

		expect(() => stack.warm()).not.toThrow();
		expect(warn).toHaveBeenCalled();
		// The failed render aborts its own kind, but warm-up keeps going through
		// the remaining kinds and the clean base frame.
		expect(composer.renderCalls).toHaveLength(4);

		stack.dispose();
		warn.mockRestore();
	});
});

describe("createPostStack dispose", () => {
	it("disposes the composer (and thus every effect) exactly once", () => {
		const stack = createPostStack(renderer, scene, camera);
		const composer = mocks.instances.composer[0];

		stack.dispose();
		expect(composer.dispose).toHaveBeenCalledTimes(1);
		// The composer cascade disposes each pass and, via EffectPass, each effect.
		expect(mocks.instances.vignette[0].dispose).toHaveBeenCalledTimes(1);
		expect(mocks.instances.chromatic[0].dispose).toHaveBeenCalledTimes(1);
		expect(mocks.instances.noise[0].dispose).toHaveBeenCalledTimes(1);
		expect(mocks.instances.kawaseBlur[0].dispose).toHaveBeenCalledTimes(1);

		// Idempotent: a second dispose changes nothing.
		stack.dispose();
		expect(composer.dispose).toHaveBeenCalledTimes(1);
	});
});
