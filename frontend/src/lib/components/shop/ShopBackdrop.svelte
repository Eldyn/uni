<!-- The Shop and My Collection backdrop: one WebGL2 canvas that paints solid
     two-tone cards sweeping large arcs around drifting magnetic poles, in the
     palette of bg_full.png (base, mid, hint) and alpha 1.0. Thin wavy
     dithered field lines follow the orbits; a focal card at a fixed anchor
     carries a broad diffuse dither glow. Motion smear is off for now behind
     BACKDROP_TRAIL_ENABLED in backdropCards.ts. The dim prop fades the field
     lines and glow, never the cards or the void. Cards sample the whole
     86x120 face cell, so the frame, pips and artwork are present, and flip
     to the normal back sprite; they leave the pane fully before they
     reappear. The backing store renders at 0.6x CSS resolution with the DPR
     capped at 1, then CSS-upscales with image-rendering: pixelated. It sits
     behind the screen, ignores pointer events, draws at most 30 frames per
     second, stops while the tab is hidden, and draws one still frame under
     reduced motion or on a slow-update display. It is fixed over the pane's
     measured rect, so it covers the whole pane at every scroll offset and
     never paints over the shell chrome. Without WebGL2 the flat base colour
     of the host is the whole backdrop. -->
<script lang="ts">
	import { onDestroy, onMount } from "svelte";
	import { storeGame } from "$stores/game.svelte";
	import { BACKDROP_FIELD_LINE_SHARE, BACKDROP_FRAGMENT_SOURCE } from "$lib/shop/backdrop.glsl";
	import {
		BACKDROP_TRAIL_ENABLED,
		backdropCardPoses,
		backdropOrbitUniforms,
		backdropTrailPoses
	} from "$lib/shop/backdropCards";
	import { backdropRenderSize, backdropUniforms } from "$lib/shop/backdropParams";
	import {
		BACKDROP_STILL_TIME_S,
		prefersStillBackdrop,
		shouldDrawFrame
	} from "$lib/shop/backdropTiming";
	import {
		BACKDROP_CARD_BACK_URL,
		loadCardBackTexture,
		type CardBackTexture
	} from "$lib/shop/cardBackTexture";
	import {
		BACKDROP_FACE_DEFAULT_COUNT,
		BACKDROP_FACE_FULL_UV,
		loadCardFaceAtlas,
		type CardFaceAtlas
	} from "$lib/shop/cardFaceAtlas";
	import { BACKDROP_HOLE_URL, backdropHoleState } from "$lib/shop/backdropHole";
	import { hexToCss } from "$lib/shaders/homePalette";
	import { storeTheme } from "$stores/theme.svelte";

	// A full-screen triangle: the vertex shader writes clip space directly, so
	// the fragment shader can derive uv from gl_FragCoord alone.
	const VERTEX_SOURCE = `#version 300 es
in vec2 aPosition;
void main() {
	gl_Position = vec4(aPosition, 0.0, 1.0);
}
`;

	let { dim = 0 }: { dim?: number } = $props();

	/** The fallback field under the canvas and the whole backdrop without WebGL2. */
	let baseCss = $derived(hexToCss(storeTheme.palette.homeBase));

	let host: HTMLDivElement | undefined = $state();
	let ready = $state(false);

	let gl: WebGL2RenderingContext | null = null;
	let canvas: HTMLCanvasElement | null = null;
	let program: WebGLProgram | null = null;
	let cardBack: CardBackTexture | null = null;
	let faceAtlas: CardFaceAtlas | null = null;
	let holeTexture: CardBackTexture | null = null;
	let uniforms: {
		base: WebGLUniformLocation | null;
		mid: WebGLUniformLocation | null;
		hint: WebGLUniformLocation | null;
		shade: WebGLUniformLocation | null;
		cardBack: WebGLUniformLocation | null;
		hasCardBack: WebGLUniformLocation | null;
		cardFaces: WebGLUniformLocation | null;
		faceCount: WebGLUniformLocation | null;
		faceMask: WebGLUniformLocation | null;
		faceUvRect: WebGLUniformLocation | null;
		hole: WebGLUniformLocation | null;
		hasHole: WebGLUniformLocation | null;
		holeCenter: WebGLUniformLocation | null;
		holeHalfSize: WebGLUniformLocation | null;
		holeRotation: WebGLUniformLocation | null;
		holeGlowRadius: WebGLUniformLocation | null;
		holeGlowStrength: WebGLUniformLocation | null;
		orbits: WebGLUniformLocation | null;
		fieldLineShare: WebGLUniformLocation | null;
		fieldPhase: WebGLUniformLocation | null;
		cards: WebGLUniformLocation | null;
		motion: WebGLUniformLocation | null;
		size: WebGLUniformLocation | null;
		trail: WebGLUniformLocation | null;
		trailLimit: WebGLUniformLocation | null;
	} | null = null;

	let rafId: number | null = null;
	let stillFrame = false;
	let resizeObserver: ResizeObserver | null = null;
	let visibilityObserver: IntersectionObserver | null = null;
	let onScreen = true;
	let windowResizeHandler: (() => void) | null = null;
	let lastDrawSeconds: number | null = null;

	function compileShader(context: WebGL2RenderingContext, type: number, source: string) {
		const shader = context.createShader(type);
		if (!shader) throw new Error("shop backdrop: createShader failed");
		context.shaderSource(shader, source);
		context.compileShader(shader);
		if (!context.getShaderParameter(shader, context.COMPILE_STATUS)) {
			const log = context.getShaderInfoLog(shader);
			context.deleteShader(shader);
			throw new Error(`shop backdrop: shader failed to compile: ${log}`);
		}
		return shader;
	}

	function buildProgram(context: WebGL2RenderingContext): WebGLProgram {
		const vertex = compileShader(context, context.VERTEX_SHADER, VERTEX_SOURCE);
		const fragment = compileShader(context, context.FRAGMENT_SHADER, BACKDROP_FRAGMENT_SOURCE);
		const linked = context.createProgram();
		if (!linked) throw new Error("shop backdrop: createProgram failed");
		context.attachShader(linked, vertex);
		context.attachShader(linked, fragment);
		context.linkProgram(linked);
		context.deleteShader(vertex);
		context.deleteShader(fragment);
		if (!context.getProgramParameter(linked, context.LINK_STATUS)) {
			const log = context.getProgramInfoLog(linked);
			context.deleteProgram(linked);
			throw new Error(`shop backdrop: program failed to link: ${log}`);
		}
		return linked;
	}

	function configureGeometry(context: WebGL2RenderingContext, linked: WebGLProgram): void {
		const buffer = context.createBuffer();
		context.bindBuffer(context.ARRAY_BUFFER, buffer);
		context.bufferData(
			context.ARRAY_BUFFER,
			new Float32Array([-1, -1, 3, -1, -1, 3]),
			context.STATIC_DRAW
		);
		const position = context.getAttribLocation(linked, "aPosition");
		context.enableVertexAttribArray(position);
		context.vertexAttribPointer(position, 2, context.FLOAT, false, 0, 0);
	}

	function resize(context: WebGL2RenderingContext, target: HTMLCanvasElement): void {
		const box = host?.getBoundingClientRect();
		const ratio = typeof window === "undefined" ? 1 : window.devicePixelRatio;
		const { width, height } = backdropRenderSize(box?.width ?? 0, box?.height ?? 0, ratio);
		if (target.width !== width) target.width = width;
		if (target.height !== height) target.height = height;
		context.viewport(0, 0, width, height);
		// INFO: a resize reallocates and clears the canvas, so still mode must
		// repaint the last frame instead of waiting for a loop that never runs.
		// Before the first frame there is nothing to repaint.
		if (lastDrawSeconds !== null) draw(lastDrawSeconds);
	}

	/**
	 * Copies the screen pane's box onto the fixed host. A fixed box is placed
	 * against the viewport, so the pane rect keeps it over the pane; the pane
	 * scrolls its content without moving, so the host stays put at any scroll
	 * offset and never paints over the shell's chrome.
	 */
	function place(): void {
		const pane = host?.parentElement;
		if (!pane || !host) return;
		const box = pane.getBoundingClientRect();
		host.style.top = `${box.top}px`;
		host.style.left = `${box.left}px`;
		host.style.width = `${box.width}px`;
		host.style.height = `${box.height}px`;
	}

	function refresh(): void {
		place();
		if (gl && canvas) resize(gl, canvas);
	}

	function draw(timeSeconds: number): void {
		if (!gl || !program || !uniforms || !canvas) return;
		const palette = backdropUniforms(dim, storeTheme.scheme);
		const faceCount = faceAtlas?.count || BACKDROP_FACE_DEFAULT_COUNT;
		const faceUv = faceAtlas?.uvRect ?? BACKDROP_FACE_FULL_UV;
		const poses = backdropCardPoses(timeSeconds, canvas.width, canvas.height, faceCount);
		const orbits = backdropOrbitUniforms(timeSeconds, canvas.width, canvas.height);
		const trail = BACKDROP_TRAIL_ENABLED
			? backdropTrailPoses(timeSeconds, canvas.width, canvas.height)
			: null;
		const hole = backdropHoleState(timeSeconds, canvas.width, canvas.height);
		gl.useProgram(program);
		gl.uniform3f(uniforms.base, ...palette.base);
		gl.uniform3f(uniforms.mid, ...palette.mid);
		gl.uniform3f(uniforms.hint, ...palette.hint);
		gl.uniform1f(uniforms.shade, palette.shade);
		gl.uniform1f(uniforms.hasCardBack, cardBack?.ready ? 1 : 0);
		gl.uniform1i(uniforms.faceMask, faceAtlas?.mask ?? 0);
		gl.uniform1i(uniforms.faceCount, Math.max(1, faceCount));
		gl.uniform4f(uniforms.faceUvRect, ...faceUv);
		gl.uniform1f(uniforms.hasHole, holeTexture?.ready ? 1 : 0);
		gl.uniform2f(uniforms.holeCenter, hole.x, hole.y);
		gl.uniform2f(uniforms.holeHalfSize, hole.halfWidth, hole.halfHeight);
		gl.uniform2f(uniforms.holeRotation, hole.cos, hole.sin);
		gl.uniform1f(uniforms.holeGlowRadius, hole.glowRadius);
		gl.uniform1f(uniforms.holeGlowStrength, hole.glowStrength);
		gl.uniform4fv(uniforms.orbits, orbits);
		gl.uniform1f(uniforms.fieldLineShare, BACKDROP_FIELD_LINE_SHARE);
		gl.uniform1f(uniforms.fieldPhase, timeSeconds * 0.2);
		gl.uniform4fv(uniforms.cards, poses.cards);
		gl.uniform4fv(uniforms.motion, poses.motion);
		gl.uniform4fv(uniforms.size, poses.size);
		if (trail) {
			gl.uniform4fv(uniforms.trail, trail);
			gl.uniform1f(uniforms.trailLimit, Math.min(canvas.width, canvas.height) * 0.3);
		}
		gl.drawArrays(gl.TRIANGLES, 0, 3);
		lastDrawSeconds = timeSeconds;
	}

	let lastDrawMs = Number.NEGATIVE_INFINITY;

	/** The loop only earns its frames while the pane can be seen and no match
	 *  runs; a still frame never loops, so it has nothing to gate. */
	function shouldLoop(): boolean {
		return !document.hidden && onScreen && !storeGame.inMatch;
	}

	function syncLoop(): void {
		if (stillFrame) return;
		if (shouldLoop()) start();
		else stop();
	}

	function frame(timeMs: number): void {
		if (!shouldLoop()) {
			rafId = null;
			return;
		}
		if (shouldDrawFrame(timeMs, lastDrawMs)) {
			draw(timeMs / 1000);
			lastDrawMs = timeMs;
		}
		rafId = requestAnimationFrame(frame);
	}

	function start(): void {
		if (rafId !== null || !gl) return;
		if (stillFrame) {
			draw(BACKDROP_STILL_TIME_S);
			return;
		}
		rafId = requestAnimationFrame(frame);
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

	function onCardBackReady(): void {
		// INFO: the texture can arrive after the one still frame; repaint it.
		if (stillFrame && lastDrawSeconds !== null) draw(lastDrawSeconds);
	}

	function onFaceAtlasReady(): void {
		if (stillFrame && lastDrawSeconds !== null) draw(lastDrawSeconds);
	}

	function onHoleReady(): void {
		if (stillFrame && lastDrawSeconds !== null) draw(lastDrawSeconds);
	}

	function dispose(): void {
		stop();
		resizeObserver?.disconnect();
		resizeObserver = null;
		visibilityObserver?.disconnect();
		visibilityObserver = null;
		document.removeEventListener("visibilitychange", onVisibilityChange);
		if (windowResizeHandler) {
			window.removeEventListener("resize", windowResizeHandler);
			windowResizeHandler = null;
		}
		cardBack?.dispose();
		cardBack = null;
		faceAtlas?.dispose();
		faceAtlas = null;
		holeTexture?.dispose();
		holeTexture = null;
		if (gl) {
			gl.getExtension("WEBGL_lose_context")?.loseContext();
		}
		gl = null;
		program = null;
		uniforms = null;
		canvas?.remove();
		canvas = null;
	}

	onMount(() => {
		if (typeof window === "undefined") return;
		stillFrame = prefersStillBackdrop();

		// INFO: place first, so the base colour already fills the pane on the
		// no-WebGL2 fallback and before the first frame is drawn.
		refresh();

		// INFO: the fixed host is sized from the pane, so observe the pane: the
		// host itself no longer changes size when the shell layout moves.
		const pane = host?.parentElement;
		if (typeof ResizeObserver !== "undefined" && pane) {
			resizeObserver = new ResizeObserver(refresh);
			resizeObserver.observe(pane);
		}

		// INFO: the ResizeObserver misses zoom changes; repaint on those too.
		windowResizeHandler = refresh;
		window.addEventListener("resize", windowResizeHandler);

		const target = document.createElement("canvas");
		const context = target.getContext("webgl2") as WebGL2RenderingContext | null;
		if (!context) return;

		try {
			const linked = buildProgram(context);
			context.useProgram(linked);
			configureGeometry(context, linked);
			gl = context;
			canvas = target;
			program = linked;
			uniforms = {
				base: context.getUniformLocation(linked, "uBase"),
				mid: context.getUniformLocation(linked, "uMid"),
				hint: context.getUniformLocation(linked, "uHint"),
				shade: context.getUniformLocation(linked, "uShade"),
				cardBack: context.getUniformLocation(linked, "uCardBack"),
				hasCardBack: context.getUniformLocation(linked, "uHasCardBack"),
				cardFaces: context.getUniformLocation(linked, "uCardFaces"),
				faceCount: context.getUniformLocation(linked, "uFaceCount"),
				faceMask: context.getUniformLocation(linked, "uFaceMask"),
				faceUvRect: context.getUniformLocation(linked, "uFaceUvRect"),
				hole: context.getUniformLocation(linked, "uHole"),
				hasHole: context.getUniformLocation(linked, "uHasHole"),
				holeCenter: context.getUniformLocation(linked, "uHoleCenter"),
				holeHalfSize: context.getUniformLocation(linked, "uHoleHalfSize"),
				holeRotation: context.getUniformLocation(linked, "uHoleRotation"),
				holeGlowRadius: context.getUniformLocation(linked, "uHoleGlowRadius"),
				holeGlowStrength: context.getUniformLocation(linked, "uHoleGlowStrength"),
				orbits: context.getUniformLocation(linked, "uOrbits[0]"),
				fieldLineShare: context.getUniformLocation(linked, "uFieldLineShare"),
				fieldPhase: context.getUniformLocation(linked, "uFieldPhase"),
				cards: context.getUniformLocation(linked, "uCards[0]"),
				motion: context.getUniformLocation(linked, "uCardMotion[0]"),
				size: context.getUniformLocation(linked, "uCardSize[0]"),
				trail: context.getUniformLocation(linked, "uTrail[0]"),
				trailLimit: context.getUniformLocation(linked, "uTrailLimit")
			};
			resize(context, target);
			host?.appendChild(target);

			context.activeTexture(context.TEXTURE0);
			context.uniform1i(uniforms.cardBack, 0);
			cardBack = loadCardBackTexture(context, onCardBackReady, BACKDROP_CARD_BACK_URL, 0);
			context.bindTexture(context.TEXTURE_2D, cardBack.texture);

			context.activeTexture(context.TEXTURE1);
			context.uniform1i(uniforms.cardFaces, 1);
			faceAtlas = loadCardFaceAtlas(context, onFaceAtlasReady, { unit: 1 });
			context.bindTexture(context.TEXTURE_2D, faceAtlas.texture);

			context.activeTexture(context.TEXTURE2);
			context.uniform1i(uniforms.hole, 2);
			holeTexture = loadCardBackTexture(context, onHoleReady, BACKDROP_HOLE_URL, 2);
			context.bindTexture(context.TEXTURE_2D, holeTexture.texture);

			ready = true;
		} catch {
			context.getExtension("WEBGL_lose_context")?.loseContext();
			return;
		}

		document.addEventListener("visibilitychange", onVisibilityChange);
		if (typeof IntersectionObserver !== "undefined" && host) {
			visibilityObserver = new IntersectionObserver(onIntersection);
			visibilityObserver.observe(host);
		}
		if (stillFrame) start();
		else syncLoop();
	});

	$effect(() => {
		void storeGame.inMatch;
		syncLoop();
	});

	// INFO: a still frame and a stopped loop do not repaint on their own, and
	// the OS theme can flip with the canvas idle. Only the shader values change:
	// the pane's own background is a CSS token and follows on its own.
	let drawnScheme = storeTheme.scheme;
	$effect(() => {
		const scheme = storeTheme.scheme;
		if (scheme === drawnScheme) return;
		drawnScheme = scheme;
		if (lastDrawSeconds !== null) draw(lastDrawSeconds);
	});

	onDestroy(dispose);
</script>

<div
	class="shop-backdrop"
	data-webgl={ready}
	bind:this={host}
	style:background-color={baseCss}
	aria-hidden="true"
></div>

<style>
	/* INFO: fixed, so the canvas stays over the pane at every scroll offset.
	   `place()` copies the pane's rect onto it; the base color is the fallback
	   under the canvas and the whole backdrop without WebGL2. */
	.shop-backdrop {
		position: fixed;
		top: 0;
		left: 0;
		z-index: 0;
		overflow: hidden;
		pointer-events: none;
	}

	.shop-backdrop :global(canvas) {
		display: block;
		width: 100%;
		height: 100%;
		image-rendering: pixelated;
	}
</style>
