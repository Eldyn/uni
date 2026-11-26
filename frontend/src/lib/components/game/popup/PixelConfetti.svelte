<!-- Full-screen pixel confetti for the end screen. A transparent WebGL2 layer
     with pointer-events off; the vertex shader flies each chip on its arc and
     stretches fast chips into smears. The clock steps at 12 fps. Reduced
     motion draws one still frame. No WebGL2 draws nothing. -->
<script lang="ts">
	import { onMount } from "svelte";
	import { storeWebglCapability } from "$stores/webglCapability.svelte";
	import {
		CONFETTI_FPS,
		CONFETTI_TUNING,
		createConfetti,
		parseHexColour,
		quantizeTime,
		SMEAR_CAP,
		type ConfettiVariant
	} from "./confetti";

	let { variant, seed = Date.now() }: { variant: ConfettiVariant; seed?: number } = $props();

	let canvas: HTMLCanvasElement | undefined = $state();
	const still = $derived(storeWebglCapability.reducedMotion);

	/** Chips snap to this many CSS pixels, so they read as pixel art. */
	const PIXEL_SNAP = 2;

	const VERTEX = `#version 300 es
in vec2 a_corner;
in vec4 a_launch;
in vec4 a_style;
uniform float u_time;
uniform float u_gravity;
uniform float u_smear;
uniform float u_smearCap;
uniform float u_snap;
uniform vec2 u_resolution;
uniform vec3 u_palette[8];
out vec3 v_colour;
out float v_alpha;
void main() {
	float local = u_time - a_style.x;
	v_alpha = local < 0.0 ? 0.0 : 1.0;
	local = max(local, 0.0);
	vec2 velocity = vec2(a_launch.z, a_launch.w + u_gravity * local);
	vec2 centre = a_launch.xy + a_launch.zw * local + vec2(0.0, 0.5 * u_gravity * local * local);
	float size = a_style.y;
	float speed = length(velocity);
	float stretch = size + min(speed * u_smear, size * u_smearCap);
	vec2 along = speed > 0.001 ? velocity / speed : vec2(0.0, 1.0);
	vec2 across = vec2(-along.y, along.x);
	vec2 offset = along * a_corner.x * stretch + across * a_corner.y * size;
	vec2 pixel = floor((centre + offset) / u_snap + 0.5) * u_snap;
	vec2 clip = pixel / u_resolution * 2.0 - 1.0;
	gl_Position = vec4(clip.x, -clip.y, 0.0, 1.0);
	v_colour = u_palette[int(a_style.z)];
}`;

	const FRAGMENT = `#version 300 es
precision mediump float;
in vec3 v_colour;
in float v_alpha;
out vec4 outColour;
void main() {
	outColour = vec4(v_colour * v_alpha, v_alpha);
}`;

	function compile(gl: WebGL2RenderingContext, type: number, source: string): WebGLShader | null {
		const shader = gl.createShader(type);
		if (shader === null) return null;
		gl.shaderSource(shader, source);
		gl.compileShader(shader);
		if (!gl.getShaderParameter(shader, gl.COMPILE_STATUS)) {
			gl.deleteShader(shader);
			return null;
		}
		return shader;
	}

	function readPalette(names: readonly string[]): Float32Array {
		const style = getComputedStyle(document.documentElement);
		const values = new Float32Array(8 * 3);
		names.slice(0, 8).forEach((name, index) => {
			values.set(parseHexColour(style.getPropertyValue(name)), index * 3);
		});
		return values;
	}

	onMount(() => {
		if (canvas === undefined) return;
		// INFO: the game UI layer is its own stacking context (z-index 10), so
		// the layer moves to <body> to stack above the portaled end modal.
		const layer = canvas;
		document.body.appendChild(layer);
		const detach = () => layer.remove();
		const gl = canvas.getContext("webgl2", { premultipliedAlpha: true, antialias: false });
		if (gl === null) return detach;

		const vertex = compile(gl, gl.VERTEX_SHADER, VERTEX);
		const fragment = compile(gl, gl.FRAGMENT_SHADER, FRAGMENT);
		if (vertex === null || fragment === null) return detach;
		const program = gl.createProgram();
		gl.attachShader(program, vertex);
		gl.attachShader(program, fragment);
		gl.linkProgram(program);
		if (!gl.getProgramParameter(program, gl.LINK_STATUS)) return detach;

		const tuning = CONFETTI_TUNING[variant];
		let viewWidth = window.innerWidth;
		let viewHeight = window.innerHeight;
		const ratio = Math.min(window.devicePixelRatio || 1, 2);
		canvas.width = Math.round(viewWidth * ratio);
		canvas.height = Math.round(viewHeight * ratio);

		const particles = createConfetti(variant, viewWidth, viewHeight, seed);
		const launch = new Float32Array(particles.length * 4);
		const style = new Float32Array(particles.length * 4);
		particles.forEach((chip, index) => {
			launch.set([chip.x, chip.y, chip.vx, chip.vy], index * 4);
			style.set([chip.delay, chip.size, chip.colour, 0], index * 4);
		});

		const vao = gl.createVertexArray();
		gl.bindVertexArray(vao);
		const buffers: WebGLBuffer[] = [];
		function attribute(name: string, data: Float32Array, size: number, divisor: number): void {
			const buffer = gl!.createBuffer();
			buffers.push(buffer);
			gl!.bindBuffer(gl!.ARRAY_BUFFER, buffer);
			gl!.bufferData(gl!.ARRAY_BUFFER, data, gl!.STATIC_DRAW);
			const location = gl!.getAttribLocation(program, name);
			gl!.enableVertexAttribArray(location);
			gl!.vertexAttribPointer(location, size, gl!.FLOAT, false, 0, 0);
			gl!.vertexAttribDivisor(location, divisor);
		}
		attribute("a_corner", new Float32Array([-0.5, -0.5, 0.5, -0.5, -0.5, 0.5, 0.5, 0.5]), 2, 0);
		attribute("a_launch", launch, 4, 1);
		attribute("a_style", style, 4, 1);

		gl.useProgram(program);
		gl.uniform1f(gl.getUniformLocation(program, "u_gravity"), tuning.gravity);
		gl.uniform1f(gl.getUniformLocation(program, "u_smear"), tuning.smear);
		gl.uniform1f(gl.getUniformLocation(program, "u_smearCap"), SMEAR_CAP);
		gl.uniform1f(gl.getUniformLocation(program, "u_snap"), PIXEL_SNAP);
		const resolutionLocation = gl.getUniformLocation(program, "u_resolution");
		gl.uniform2f(resolutionLocation, viewWidth, viewHeight);
		gl.uniform3fv(gl.getUniformLocation(program, "u_palette"), readPalette(tuning.palette));
		const timeLocation = gl.getUniformLocation(program, "u_time");
		gl.viewport(0, 0, canvas.width, canvas.height);
		gl.enable(gl.BLEND);
		gl.blendFunc(gl.ONE, gl.ONE_MINUS_SRC_ALPHA);

		function draw(time: number): void {
			gl!.clearColor(0, 0, 0, 0);
			gl!.clear(gl!.COLOR_BUFFER_BIT);
			gl!.uniform1f(timeLocation, time);
			gl!.drawArraysInstanced(gl!.TRIANGLE_STRIP, 0, 4, particles.length);
		}

		function resize(): void {
			viewWidth = window.innerWidth;
			viewHeight = window.innerHeight;
			canvas.width = Math.round(viewWidth * ratio);
			canvas.height = Math.round(viewHeight * ratio);
			gl.viewport(0, 0, canvas.width, canvas.height);
			gl.uniform2f(resolutionLocation, viewWidth, viewHeight);
			if (still) draw(tuning.stillTime);
		}
		window.addEventListener("resize", resize);

		// INFO: the modal raises its own z-index on every open, so read the live
		// top after the effects flush instead of fixing a number a long session
		// could overtake.
		const lift = requestAnimationFrame(() => {
			let top = 10000;
			document.querySelectorAll<HTMLElement>(".modal-overlay").forEach((overlay) => {
				const z = Number.parseInt(overlay.style.zIndex, 10);
				if (Number.isFinite(z)) top = Math.max(top, z);
			});
			layer.style.zIndex = String(top + 1);
		});

		let frameRequest = 0;
		if (still) {
			draw(tuning.stillTime);
		} else {
			const start = performance.now();
			let lastFrame = -1;
			const tick = (now: number) => {
				const elapsed = (now - start) / 1000;
				if (elapsed > tuning.duration) {
					gl!.clear(gl!.COLOR_BUFFER_BIT);
					return;
				}
				const frame = Math.floor(elapsed * CONFETTI_FPS);
				if (frame !== lastFrame) {
					lastFrame = frame;
					draw(quantizeTime(elapsed));
				}
				frameRequest = requestAnimationFrame(tick);
			};
			frameRequest = requestAnimationFrame(tick);
		}

		return () => {
			window.removeEventListener("resize", resize);
			cancelAnimationFrame(lift);
			cancelAnimationFrame(frameRequest);
			buffers.forEach((buffer) => gl.deleteBuffer(buffer));
			gl.deleteVertexArray(vao);
			gl.deleteProgram(program);
			gl.deleteShader(vertex);
			gl.deleteShader(fragment);
			gl.getExtension("WEBGL_lose_context")?.loseContext();
			detach();
		};
	});
</script>

<canvas
	bind:this={canvas}
	class="pixel-confetti"
	data-variant={variant}
	data-still={still}
	aria-hidden="true"
></canvas>

<style>
	/* INFO: z-index is set from the live modal top at mount; pointer events stay
	   off, so the popup keeps every click. */
	.pixel-confetti {
		position: fixed;
		inset: 0;
		width: 100vw;
		height: 100vh;
		pointer-events: none;
		image-rendering: pixelated;
	}
</style>
