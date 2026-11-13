/**
 * @file postStack.ts
 * @brief Owns the board's `EffectComposer`: one render pass, then one pass per
 * screen-effect kind, driven by `storeScreenEffect`'s published `values`.
 *
 * The composer takes over canvas rendering from Threlte's auto-render task
 * (`autoRender={false}` on the board canvas), so the plain scene still draws
 * through its `RenderPass` while the effect passes stay disabled. `setValues`
 * maps the store's per-kind intensity onto each effect and flips `enabled`,
 * diffing against the last applied intensity so a fresh (identity-unstable)
 * `values` record is a cheap no-op. `warm()` pre-compiles every effect shader
 * offscreen behind the loading screen, exactly like `rendererWarmup.ts`: a
 * failure warns and never throws.
 */

import {
	BlendFunction,
	ChromaticAberrationEffect,
	EffectComposer,
	EffectPass,
	KawaseBlurPass,
	KernelSize,
	NoiseEffect,
	RenderPass,
	VignetteEffect,
	type Pass
} from "postprocessing";
import { Vector2 } from "three";
import type { Camera, Scene, WebGLRenderer } from "three";
import { SCREEN_EFFECT_KINDS, effectPassParams, type ScreenEffectKind } from "./screenEffect";

/** The per-kind intensities published by `storeScreenEffect.values`. */
export type ScreenEffectValues = Record<ScreenEffectKind, number>;

/** The composer stack handed back to `PostStack.svelte`. */
export interface PostStack {
	composer: EffectComposer;
	render(delta: number): void;
	setSize(width: number, height: number): void;
	setCamera(camera: Camera): void;
	setValues(values: ScreenEffectValues): void;
	warm(): void;
	dispose(): void;
}

/**
 * `postprocessing` ships no `BlurEffect` (blur is a `KawaseBlurPass`), and its
 * `kernelSize` is a coarse `KernelSize` enum (0..5) rather than a numeric
 * kernel. `effectPassParams("blur", intensity)` yields an odd kernel in
 * 1..15; map it monotonically onto the enum so the blur pass still follows the
 * store's intensity.
 */
function kawaseKernelFor(kernelSize: number): KernelSize {
	const level = Math.round((kernelSize - 1) / 2);
	return Math.min(KernelSize.HUGE, Math.max(KernelSize.VERY_SMALL, level)) as KernelSize;
}

/**
 * Builds the composer. Pure: safe to call more than once; each call returns an
 * independent stack. `dispose()` is idempotent.
 */
export function createPostStack(renderer: WebGLRenderer, scene: Scene, camera: Camera): PostStack {
	const composer = new EffectComposer(renderer);
	const renderPass = new RenderPass(scene, camera);
	composer.addPass(renderPass);

	// One effect instance per kind, in SCREEN_EFFECT_KINDS order. Three kinds
	// are single-effect EffectPasses; blur has no Effect and is a KawaseBlurPass.
	const vignetteEffect = new VignetteEffect({ darkness: 0 });
	const chromaticEffect = new ChromaticAberrationEffect({ offset: new Vector2(0, 0) });
	const grainEffect = new NoiseEffect({ blendFunction: BlendFunction.OVERLAY, premultiply: true });

	const passes: Record<ScreenEffectKind, Pass> = {
		vignette: new EffectPass(camera, vignetteEffect),
		chromatic: new EffectPass(camera, chromaticEffect),
		grain: new EffectPass(camera, grainEffect),
		blur: new KawaseBlurPass({ kernelSize: KernelSize.VERY_SMALL })
	};

	for (const kind of SCREEN_EFFECT_KINDS) {
		passes[kind].enabled = false;
		composer.addPass(passes[kind]);
	}

	// INFO: the composer gives renderToScreen to the last ADDED pass even when
	// it is disabled, so with every effect off the scene went to an offscreen
	// buffer only. The last ENABLED pass must draw to the canvas instead.
	composer.autoRenderToScreen = false;
	const orderedPasses: Pass[] = [renderPass, ...SCREEN_EFFECT_KINDS.map((kind) => passes[kind])];

	function routeToScreen(): void {
		let screenPass: Pass = renderPass;
		for (const pass of orderedPasses) if (pass.enabled) screenPass = pass;
		for (const pass of orderedPasses) pass.renderToScreen = pass === screenPass;
	}
	routeToScreen();

	// Every effect starts disabled, so every kind starts at intensity 0.
	const lastIntensity: ScreenEffectValues = {
		vignette: 0,
		chromatic: 0,
		grain: 0,
		blur: 0
	};

	let disposed = false;

	function applyValue(kind: ScreenEffectKind, intensity: number): void {
		switch (kind) {
			case "vignette":
				vignetteEffect.darkness = effectPassParams("vignette", intensity).darkness;
				break;
			case "chromatic": {
				const { offsetX, offsetY } = effectPassParams("chromatic", intensity);
				chromaticEffect.offset.set(offsetX, offsetY);
				break;
			}
			case "grain":
				grainEffect.blendMode.opacity.value = effectPassParams("grain", intensity).opacity;
				break;
			case "blur":
				(passes.blur as KawaseBlurPass).kernelSize = kawaseKernelFor(
					effectPassParams("blur", intensity).kernelSize
				);
				break;
		}
	}

	function setValues(values: ScreenEffectValues): void {
		let changed = false;
		for (const kind of SCREEN_EFFECT_KINDS) {
			const intensity = values[kind];
			if (intensity === lastIntensity[kind]) continue;
			lastIntensity[kind] = intensity;
			applyValue(kind, intensity);
			passes[kind].enabled = intensity > 0;
			changed = true;
		}
		if (changed) routeToScreen();
	}

	function setSize(width: number, height: number): void {
		composer.setSize(width, height);
	}

	function setCamera(camera: Camera): void {
		composer.setMainCamera(camera);
	}

	function render(delta: number): void {
		composer.render(delta);
	}

	function warm(): void {
		// Compile each effect's shader alone, offscreen, then the clean base
		// frame. A stalled or failed warm-up must never keep the match from
		// starting — warn, never throw, matching rendererWarmup.ts.
		for (const kind of SCREEN_EFFECT_KINDS) {
			const pass = passes[kind];
			if (pass.enabled) continue;
			try {
				pass.enabled = true;
				routeToScreen();
				composer.render(0);
			} catch (err) {
				console.warn(`postStack: warm-up render failed for "${kind}"`, err);
			} finally {
				pass.enabled = false;
				routeToScreen();
			}
		}
		try {
			composer.render(0);
		} catch (err) {
			console.warn("postStack: base warm-up render failed", err);
		}
	}

	function dispose(): void {
		if (disposed) return;
		disposed = true;
		// composer.dispose() disposes every pass, and each EffectPass disposes
		// its effects, so the cascade frees the three Effect instances too.
		composer.dispose();
	}

	return { composer, render, setSize, setCamera, setValues, warm, dispose };
}
