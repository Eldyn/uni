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
	import { createPostStack, type PostStack } from "./postStack";

	const { renderer, scene, camera, size, renderStage, mainStage, invalidate } = useThrelte();

	let stack = $state<PostStack | null>(null);
	// The last size pushed into the composer. `size.current` is a fresh object
	// on every read, so this memo is what makes `setSize` a change-only call.
	let lastSize: { width: number; height: number } | null = null;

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
		}
	});

	onMount(() => {
		return () => {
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
				if (!lastSize || lastSize.width !== measured.width || lastSize.height !== measured.height) {
					lastSize = { width: measured.width, height: measured.height };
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
	// render stage run) while the store still holds an active effect.
	useTask(
		() => {
			if (storeScreenEffect.activeCount > 0) {
				invalidate();
			}
		},
		{ stage: mainStage, autoInvalidate: false }
	);
</script>
