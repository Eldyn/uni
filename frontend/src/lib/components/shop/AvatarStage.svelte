<!-- The 3D avatar stage: a Threlte orthographic canvas showing the baked strip
     on a textured plane, with a ground glow disc under it. The pose is static;
     the strip steps through its 5 frames on the shared 120 ms clock and asks
     for a render on each step, stopping while the tab is hidden. Without WebGL
     the plain Avatar is the fallback, so the preview never blocks the screen. -->
<script lang="ts">
	import { onDestroy, onMount } from "svelte";
	import { Canvas, T } from "@threlte/core";
	import type { CanvasTexture } from "three";
	import AvatarFit from "$components/common/AvatarFit.svelte";
	import AvatarStageStrip from "$components/shop/AvatarStageStrip.svelte";
	import { loadAvatarTexture } from "$components/game/three/avatarTexture";
	import { wholePixelScale } from "$lib/avatar/pixelScale";
	import { FRAME_COUNT, FRAME_MS, FRAME_SIZE, type Loadout } from "$lib/avatar/types";
	import { storeGame } from "$stores/game.svelte";

	let { loadout = null, bot = false }: { loadout: Loadout | null; bot?: boolean } = $props();

	/** WebGL is decided once: a missing context must never mount a Canvas. */
	function detectWebGL(): boolean {
		if (typeof document === "undefined") return false;
		try {
			const canvas = document.createElement("canvas");
			const context = canvas.getContext("webgl2") ?? canvas.getContext("webgl");
			if (!context) return false;
			context.getExtension?.("WEBGL_lose_context")?.loseContext();
			return true;
		} catch {
			return false;
		}
	}

	const webgl = detectWebGL();

	let texture = $state.raw<CanvasTexture | null>(null);
	let frame = $state(0);
	let stageWidth = $state(0);
	let stageHeight = $state(0);
	const pixelScale = $derived(wholePixelScale(Math.min(stageWidth, stageHeight)));

	let host: HTMLDivElement | undefined = $state();
	let rafId: number | null = null;
	let lastTime: number | null = null;
	let frameElapsed = 0;
	let reducedMotion = false;
	let visibilityObserver: IntersectionObserver | null = null;
	let onScreen = true;

	$effect(() => {
		if (!webgl) return;

		const nextLoadout = loadout;
		const nextBot = bot;
		let cancelled = false;

		loadAvatarTexture(nextLoadout, nextBot)
			.then((loaded) => {
				if (cancelled) {
					loaded.dispose();
					return;
				}
				// INFO: swap in the new strip and retire the one it replaces, so
				// a loadout change never leaks a CanvasTexture.
				texture?.dispose();
				texture = loaded;
			})
			.catch(() => {
				// WARN: a failed bake keeps the previous strip on screen.
			});

		return () => {
			cancelled = true;
		};
	});

	function stepFrames(deltaMs: number): void {
		frameElapsed += deltaMs;
		while (frameElapsed >= FRAME_MS) {
			frameElapsed -= FRAME_MS;
			frame = (frame + 1) % FRAME_COUNT;
		}
	}

	function tick(now: number): void {
		if (!shouldLoop()) {
			rafId = null;
			return;
		}

		if (lastTime === null) lastTime = now;
		const deltaMs = now - lastTime;
		lastTime = now;

		stepFrames(deltaMs);

		rafId = requestAnimationFrame(tick);
	}

	/** The bob only earns frames while the stage can be seen and no match
	 *  runs; the loop stops on unmount. */
	function shouldLoop(): boolean {
		return !document.hidden && onScreen && !storeGame.inMatch;
	}

	function syncLoop(): void {
		if (shouldLoop()) start();
		else stop();
	}

	function start(): void {
		if (!webgl || rafId !== null || reducedMotion || !shouldLoop()) return;
		lastTime = null;
		rafId = requestAnimationFrame(tick);
	}

	function stop(): void {
		if (rafId === null) return;
		cancelAnimationFrame(rafId);
		rafId = null;
	}

	function onVisibilityChange(): void {
		if (document.hidden) stop();
		else syncLoop();
	}

	function onIntersection(entries: IntersectionObserverEntry[]): void {
		onScreen = entries.at(-1)?.isIntersecting ?? true;
		syncLoop();
	}

	onMount(() => {
		reducedMotion = window.matchMedia?.("(prefers-reduced-motion: reduce)").matches ?? false;
		if (!webgl) return;
		document.addEventListener("visibilitychange", onVisibilityChange);
		if (typeof IntersectionObserver !== "undefined" && host) {
			visibilityObserver = new IntersectionObserver(onIntersection);
			visibilityObserver.observe(host);
		}
		syncLoop();
	});

	$effect(() => {
		void storeGame.inMatch;
		syncLoop();
	});

	onDestroy(() => {
		stop();
		visibilityObserver?.disconnect();
		visibilityObserver = null;
		document.removeEventListener("visibilitychange", onVisibilityChange);
		texture?.dispose();
		texture = null;
	});
</script>

<div
	class="avatar-stage"
	data-webgl={webgl}
	data-frame={frame}
	data-pixel-scale={pixelScale}
	bind:this={host}
	bind:clientWidth={stageWidth}
	bind:clientHeight={stageHeight}
>
	{#if webgl}
		<Canvas>
			<T.OrthographicCamera
				makeDefault
				position={[0, 0, 4]}
				zoom={FRAME_SIZE * pixelScale}
				near={0.1}
				far={100}
			/>

			<T.Group>
				{#if texture}
					<AvatarStageStrip {texture} {frame} />
				{/if}
			</T.Group>

			<T.Mesh position.y={-0.52} rotation.x={-Math.PI / 2}>
				<T.CircleGeometry args={[0.62, 40]} />
				<T.MeshBasicMaterial color="#7c3aed" transparent opacity={0.28} depthWrite={false} />
			</T.Mesh>
		</Canvas>
	{/if}

	<!-- The fallback sprite is the stage's floor, not its ceiling: it shows
	     whenever there is no WebGL and while the baked strip is still loading,
	     so the stage never reads as an empty box. -->
	{#if !webgl || !texture}
		<div class="avatar-stage-fallback">
			<AvatarFit {loadout} {bot} />
		</div>
	{/if}
</div>

<style>
	.avatar-stage {
		position: relative;
		display: grid;
		place-items: center;
		width: 100%;
		height: 100%;
		min-height: 220px;
		overflow: hidden;
	}

	.avatar-stage :global(canvas) {
		display: block;
		width: 100%;
		height: 100%;
	}

	.avatar-stage-fallback {
		position: absolute;
		inset: 0;
		display: grid;
		place-items: center;
		pointer-events: none;
	}
</style>
