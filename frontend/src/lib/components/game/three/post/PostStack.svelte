<!-- Owns the board's render: it mounts inside the board `<Canvas>` (which has
     `autoRender={false}`), builds the EffectComposer when the device is capable,
     and drives it from Threlte's render stage. On the low tier (or with reduced
     motion) there is no composer, so the render stage falls back to the plain
     `renderer.render` path. A second task on the main stage keeps the composer
     rendering only while a screen effect is live; idle scenes stay on-demand. -->
<script lang="ts">
	import { onMount } from "svelte";
	import { useTask, useThrelte } from "@threlte/core";
	import { storePresentation } from "$stores/presentation.svelte";
	import { storeWebglCapability } from "$stores/webglCapability.svelte";
	import { storeScreenEffect } from "$stores/screenEffect.svelte";
	import { storeRenderSettings } from "$stores/renderSettings.svelte";
	import { storeAffliction } from "$stores/affliction.svelte";
	import { createPostStack, type PostStack } from "./postStack";
	import { parseScreenEffect, warnUnknownScreenEffect, type ScreenEffect } from "./screenEffect";

	const { renderer, scene, camera, size, renderStage, mainStage, invalidate } = useThrelte();

	let stack = $state<PostStack | null>(null);
	// The last size pushed into the composer. `size.current` is a fresh object
	// on every read, so this memo (including the drawing-buffer scale) is what
	// makes `setSize` a change-only call.
	let lastSize: { width: number; height: number; pixelRatio: number } | null = null;

	function capable(): boolean {
		return storePresentation.tier !== "low" && !storeWebglCapability.reducedMotion;
	}

	// Build the stack on mount when capable, tear it down when the gate closes,
	// and rebuild it when the gate reopens. Reads `tier` and `reducedMotion`
	// inside the effect so the gate is re-checked reactively.
	$effect(() => {
		if (capable()) {
			if (!stack) {
				stack = createPostStack(renderer, scene, camera.current);
				stack.warm();
				invalidate();
			}
		} else if (stack) {
			stack.dispose();
			stack = null;
			lastSize = null;
			// Draw the plain scene once, so the canvas does not keep the last
			// post-processed frame when the composer goes away.
			invalidate();
		}
	});

	// Affliction bridge: while the screen-effect gate is open, reconcile the
	// composed `screen.effect` modifiers into the controller. `sync` keys its
	// entries by position and params, so a recompute (any activation/expiry)
	// never restarts a live envelope. When the gate closes, only the affliction
	// entries are cleared — beat-fired entries belong to the beat renderer.
	$effect(() => {
		if (!storeRenderSettings.screenEffectsActive) {
			storeScreenEffect.clear("affliction");
			return;
		}
		const parsed: ScreenEffect[] = [];
		for (const modifier of storeAffliction.screenEffects) {
			const effect = parseScreenEffect(modifier);
			if (effect) parsed.push(effect);
			else warnUnknownScreenEffect(modifier);
		}
		storeScreenEffect.sync("affliction", parsed);
	});

	onMount(() => {
		return () => {
			// Teardown drops this writer's entries only; the beat stack is the
			// beat renderer's to cancel.
			storeScreenEffect.clear("affliction");
			if (stack) {
				stack.dispose();
				stack = null;
			}
		};
	});

	// Render ownership: on the render stage (runs only when Threlte should
	// render) with no auto-invalidate, draw through the composer when it exists
	// and the plain renderer otherwise, after syncing camera, values and size.
	useTask(
		(delta) => {
			const currentCamera = camera.current;
			const current = stack;
			if (current) {
				current.setCamera(currentCamera);
				current.setValues(storeScreenEffect.values);
				const measured = size.current;
				const pixelRatio = renderer.getPixelRatio();
				if (
					!lastSize ||
					lastSize.width !== measured.width ||
					lastSize.height !== measured.height ||
					lastSize.pixelRatio !== pixelRatio
				) {
					lastSize = { width: measured.width, height: measured.height, pixelRatio };
					current.setSize(measured.width, measured.height);
				}
				current.render(delta);
			} else {
				renderer.render(scene, currentCamera);
			}
		},
		{ stage: renderStage, autoInvalidate: false }
	);

	// Keep the composer rendering only while a screen effect is live: the main
	// stage runs every real frame, but only calls `invalidate()` (which lets the
	// render stage run) while the stack has something to draw. `rendering`
	// remembers the previous frame so closing the gate still draws one clean
	// frame instead of leaving the last effect frame on the canvas.
	let rendering = false;
	useTask(
		() => {
			const active = storeScreenEffect.activeCount > 0 && storeRenderSettings.screenEffectsActive;
			if (active || rendering) {
				invalidate();
			}
			rendering = active;
		},
		{ stage: mainStage, autoInvalidate: false }
	);
</script>
