<!-- The Shop and My Collection backdrop: one WebGL2 canvas that paints a
     drifting lattice of card outlines in the two home colors, with the home
     ordered dither on the home pixel grid (the dim prop fades the cards and
     never the field), with alpha 1.0. The canvas has one pixel per dither
     cell and CSS scales it up, so the cost does not grow with DPR. It sits
     behind the screen, ignores pointer events, draws at most 20 frames per
     second, stops while the tab is hidden, and draws one still frame under
     reduced motion or on a slow-update display. It is fixed over the pane's
     measured rect, so it covers the whole pane at every scroll offset and
     never paints over the shell chrome. Without WebGL2 the flat base color
     of the host is the whole backdrop. -->
<script lang="ts">
	import { onDestroy, onMount } from "svelte";
	import { BACKDROP_FRAGMENT_SOURCE } from "$lib/shop/backdrop.glsl";
	import { backdropGridSize, backdropUniforms } from "$lib/shop/backdropParams";
	import {
		BACKDROP_STILL_TIME_S,
		prefersStillBackdrop,
		shouldDrawFrame
	} from "$lib/shop/backdropTiming";
	import { HOME_BACKGROUND_BASE_CSS } from "$lib/shaders/homePalette";

	// A full-screen triangle: the vertex shader writes clip space directly, so
	// the fragment shader can derive uv from gl_FragCoord alone.
	const VERTEX_SOURCE = `#version 300 es
in vec2 aPosition;
void main() {
	gl_Position = vec4(aPosition, 0.0, 1.0);
}
`;

	let { dim = 0 }: { dim?: number } = $props();

	let host: HTMLDivElement | undefined = $state();
	let ready = $state(false);

	let gl: WebGL2RenderingContext | null = null;
	let canvas: HTMLCanvasElement | null = null;
	let program: WebGLProgram | null = null;
	let uniforms: {
		time: WebGLUniformLocation | null;
		resolution: WebGLUniformLocation | null;
		base: WebGLUniformLocation | null;
		hint: WebGLUniformLocation | null;
		shade: WebGLUniformLocation | null;
	} | null = null;

	let rafId: number | null = null;
	let stillFrame = false;
	let resizeObserver: ResizeObserver | null = null;
	let windowResizeHandler: (() => void) | null = null;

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
		const { columns: width, rows: height } = backdropGridSize(box?.width ?? 0, box?.height ?? 0);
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

	let lastDrawSeconds: number | null = null;

	function draw(timeSeconds: number): void {
		if (!gl || !program || !uniforms || !canvas) return;
		const palette = backdropUniforms(dim);
		gl.useProgram(program);
		gl.uniform1f(uniforms.time, timeSeconds);
		gl.uniform2f(uniforms.resolution, canvas.width, canvas.height);
		gl.uniform3f(uniforms.base, ...palette.base);
		gl.uniform3f(uniforms.hint, ...palette.hint);
		gl.uniform1f(uniforms.shade, palette.shade);
		gl.drawArrays(gl.TRIANGLES, 0, 3);
		lastDrawSeconds = timeSeconds;
	}

	let lastDrawMs = Number.NEGATIVE_INFINITY;

	function frame(timeMs: number): void {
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
		else start();
	}

	function dispose(): void {
		stop();
		resizeObserver?.disconnect();
		resizeObserver = null;
		if (windowResizeHandler) {
			window.removeEventListener("resize", windowResizeHandler);
			windowResizeHandler = null;
		}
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
				time: context.getUniformLocation(linked, "uTime"),
				resolution: context.getUniformLocation(linked, "uResolution"),
				base: context.getUniformLocation(linked, "uBase"),
				hint: context.getUniformLocation(linked, "uHint"),
				shade: context.getUniformLocation(linked, "uShade")
			};
			resize(context, target);
			host?.appendChild(target);
			ready = true;
		} catch {
			context.getExtension("WEBGL_lose_context")?.loseContext();
			return;
		}

		document.addEventListener("visibilitychange", onVisibilityChange);
		start();
	});

	onDestroy(dispose);
</script>

<div
	class="shop-backdrop"
	data-webgl={ready}
	bind:this={host}
	style:background-color={HOME_BACKGROUND_BASE_CSS}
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
