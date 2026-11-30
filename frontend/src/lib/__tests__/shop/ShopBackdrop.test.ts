// jsdom has no WebGL at all, so `getContext` is mocked. Tests cover the two
// paths that matter: a real (fake) WebGL2 context drives a requestAnimationFrame
// loop locked to 12 fps, and a missing context falls back to the flat base
// layer without ever scheduling a frame.

import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import { cleanup, render } from "@testing-library/svelte";
import { flushSync } from "svelte";
import ShopBackdrop from "$components/shop/ShopBackdrop.svelte";
import backdropSource from "../../components/shop/ShopBackdrop.svelte?raw";
import { backdropCardPoses } from "$lib/shop/backdropCards";
import { BACKDROP_STILL_TIME_S } from "$lib/shop/backdropTiming";
import { storeGame } from "$stores/game.svelte";

/** The body of a top-level function in the component source. */
function functionBody(source: string, name: string): string {
	const start = source.indexOf(`function ${name}(`);
	expect(start).toBeGreaterThan(-1);
	const end = source.indexOf("\n\tfunction ", start + 1);
	return source.slice(start, end === -1 ? source.length : end);
}

/** The declaration body of the first rule that starts with `selector`. */
function ruleBody(source: string, selector: string): string {
	const start = source.indexOf(selector);
	expect(start).toBeGreaterThan(-1);
	const open = source.indexOf("{", start);
	const close = source.indexOf("}", open);
	expect(open).toBeGreaterThan(-1);
	expect(close).toBeGreaterThan(open);
	return source.slice(open + 1, close);
}

/** A stand-in WebGL2 context: every method is a spy, so the tests can see the
 *  calls a real GPU would receive. */
function fakeWebgl2() {
	const loseContext = vi.fn();
	const drawArrays = vi.fn();
	const uniform1f = vi.fn();
	const uniform1i = vi.fn();
	const uniform4fv = vi.fn();
	const uniform2fv = vi.fn();
	const uniform2f = vi.fn();
	const uniform3f = vi.fn();
	const uniform4f = vi.fn();
	const texImage2D = vi.fn();
	const deleteTexture = vi.fn();
	const getUniformLocation = vi.fn((_program: unknown, name: string) => ({ name }));
	const gl = {
		TRIANGLES: 4,
		ARRAY_BUFFER: 34962,
		STATIC_DRAW: 35044,
		FLOAT: 5126,
		COMPILE_STATUS: 35713,
		LINK_STATUS: 35714,
		TEXTURE_2D: 3553,
		TEXTURE0: 33984,
		TEXTURE1: 33985,
		TEXTURE2: 33986,
		RGBA: 6408,
		UNSIGNED_BYTE: 5121,
		TEXTURE_MIN_FILTER: 10241,
		TEXTURE_MAG_FILTER: 10240,
		TEXTURE_WRAP_S: 10242,
		TEXTURE_WRAP_T: 10243,
		NEAREST: 9728,
		CLAMP_TO_EDGE: 33071,
		createShader: vi.fn(() => ({})),
		shaderSource: vi.fn(),
		compileShader: vi.fn(),
		getShaderParameter: vi.fn(() => true),
		getShaderInfoLog: vi.fn(() => ""),
		deleteShader: vi.fn(),
		createProgram: vi.fn(() => ({})),
		attachShader: vi.fn(),
		linkProgram: vi.fn(),
		getProgramParameter: vi.fn(() => true),
		getProgramInfoLog: vi.fn(() => ""),
		deleteProgram: vi.fn(),
		useProgram: vi.fn(),
		createBuffer: vi.fn(() => ({})),
		bindBuffer: vi.fn(),
		bufferData: vi.fn(),
		deleteBuffer: vi.fn(),
		getAttribLocation: vi.fn(() => 0),
		enableVertexAttribArray: vi.fn(),
		vertexAttribPointer: vi.fn(),
		getUniformLocation,
		uniform1f,
		uniform1i,
		uniform2f,
		uniform3f,
		uniform4f,
		uniform4fv,
		uniform2fv,
		viewport: vi.fn(),
		drawArrays,
		activeTexture: vi.fn(),
		createTexture: vi.fn(() => ({})),
		bindTexture: vi.fn(),
		texParameteri: vi.fn(),
		texImage2D,
		deleteTexture,
		getExtension: vi.fn((name: string) => (name === "WEBGL_lose_context" ? { loseContext } : null))
	} as unknown as WebGL2RenderingContext;

	return {
		gl,
		drawArrays,
		loseContext,
		uniform1f,
		uniform1i,
		uniform4fv,
		uniform2fv,
		uniform2f,
		uniform3f,
		uniform4f,
		texImage2D,
		deleteTexture,
		getUniformLocation
	};
}

function mockContext(
	gl: WebGL2RenderingContext | null,
	options: { draw2d?: boolean } = {}
): { drawImage: ReturnType<typeof vi.fn> } {
	const drawImage = vi.fn();
	vi.spyOn(HTMLCanvasElement.prototype, "getContext").mockImplementation(function (
		this: HTMLCanvasElement,
		type: string
	) {
		if (type === "webgl2") return gl;
		if (type === "2d" && options.draw2d !== false) {
			return { drawImage } as unknown as CanvasRenderingContext2D;
		}
		return null;
	} as unknown as HTMLCanvasElement["getContext"]);
	return { drawImage };
}

function setMatchingQueries(matching: string[]): void {
	vi.stubGlobal(
		"matchMedia",
		vi.fn((query: string) => ({
			matches: matching.includes(query),
			media: query,
			addEventListener: vi.fn(),
			removeEventListener: vi.fn()
		}))
	);
}

function setReducedMotion(reduced: boolean): void {
	setMatchingQueries(reduced ? ["(prefers-reduced-motion: reduce)"] : []);
}

function mockPaneBox(width = 1440, height = 900): void {
	vi.spyOn(HTMLElement.prototype, "getBoundingClientRect").mockReturnValue({
		top: 0,
		left: 0,
		right: width,
		bottom: height,
		width,
		height
	} as DOMRect);
}

interface FakeImageInstance {
	onload: (() => void) | null;
	onerror: (() => void) | null;
	decoding: string;
	src: string;
	width: number;
	height: number;
}

/** Captures every `new Image()` so a test can fire load or error. */
function stubImages(): FakeImageInstance[] {
	const created: FakeImageInstance[] = [];
	class FakeImage {
		onload: (() => void) | null = null;
		onerror: (() => void) | null = null;
		decoding = "";
		src = "";
		width = 1290;
		height = 120;
		constructor() {
			created.push(this);
		}
	}
	vi.stubGlobal("Image", FakeImage as unknown as typeof Image);
	return created;
}

function uniformValues(uniform1f: ReturnType<typeof vi.fn>, uniformName: string): number[] {
	return uniform1f.mock.calls
		.filter(([location]) => (location as { name: string }).name === uniformName)
		.map(([, value]) => value as number);
}

function vectorValues(
	uniform4fv: ReturnType<typeof vi.fn>,
	uniformName: string
): Float32Array | undefined {
	return uniform4fv.mock.calls.find(
		([location]) => (location as { name: string }).name === uniformName
	)?.[1] as Float32Array | undefined;
}

let frameCallback: FrameRequestCallback | null = null;

describe("ShopBackdrop", () => {
	beforeEach(() => {
		vi.stubGlobal(
			"requestAnimationFrame",
			vi.fn((callback: FrameRequestCallback) => {
				frameCallback = callback;
				return 1;
			})
		);
		vi.stubGlobal("cancelAnimationFrame", vi.fn());
		stubImages();
		setReducedMotion(false);
	});

	afterEach(() => {
		cleanup();
		vi.restoreAllMocks();
		vi.unstubAllGlobals();
		frameCallback = null;
		delete (document as { hidden?: boolean }).hidden;
	});

	it("mounts without WebGL and falls back to the flat base layer", () => {
		mockContext(null);

		const { container } = render(ShopBackdrop, { props: { dim: 0 } });
		flushSync();

		expect(container.querySelector(".shop-backdrop")).toBeTruthy();
		expect(container.querySelector("canvas")).toBeNull();
		expect(requestAnimationFrame).not.toHaveBeenCalled();
	});

	it("drives a requestAnimationFrame loop while visible", () => {
		mockContext(fakeWebgl2().gl);

		const { container } = render(ShopBackdrop, { props: { dim: 0.5 } });
		flushSync();

		expect(container.querySelector("canvas")).toBeTruthy();
		expect(requestAnimationFrame).toHaveBeenCalled();
	});

	it("cancels the loop when the document becomes hidden", () => {
		mockContext(fakeWebgl2().gl);

		render(ShopBackdrop, { props: {} });
		flushSync();
		expect(cancelAnimationFrame).not.toHaveBeenCalled();

		Object.defineProperty(document, "hidden", { configurable: true, value: true });
		document.dispatchEvent(new Event("visibilitychange"));

		expect(cancelAnimationFrame).toHaveBeenCalled();
	});

	describe("loop gate", () => {
		let observerCallback: IntersectionObserverCallback | null = null;
		const disconnect = vi.fn();

		function setOnScreen(isIntersecting: boolean): void {
			observerCallback?.(
				[{ isIntersecting } as IntersectionObserverEntry],
				{} as IntersectionObserver
			);
		}

		/** Frames the loop asks for while the callback keeps being fed. */
		function requestedFramesAfter(action: () => void): number {
			const raf = vi.mocked(requestAnimationFrame);
			raf.mockClear();
			action();
			frameCallback?.(5000);
			return raf.mock.calls.length;
		}

		beforeEach(() => {
			observerCallback = null;
			disconnect.mockClear();
			vi.stubGlobal(
				"IntersectionObserver",
				class {
					constructor(callback: IntersectionObserverCallback) {
						observerCallback = callback;
					}
					observe = vi.fn();
					disconnect = disconnect;
				}
			);
		});

		afterEach(() => {
			storeGame.state = null;
		});

		it("stops the loop when the backdrop leaves the screen and resumes on return", () => {
			mockContext(fakeWebgl2().gl);
			render(ShopBackdrop, { props: {} });
			flushSync();
			expect(requestedFramesAfter(() => {})).toBe(1);

			const stopped = requestedFramesAfter(() => setOnScreen(false));
			expect(stopped).toBe(0);
			expect(cancelAnimationFrame).toHaveBeenCalled();

			expect(requestedFramesAfter(() => setOnScreen(true))).toBe(2);
		});

		it("stops the loop while a match runs and resumes when it ends", () => {
			mockContext(fakeWebgl2().gl);
			render(ShopBackdrop, { props: {} });
			flushSync();

			const stopped = requestedFramesAfter(() => {
				storeGame.state = { is_over: false } as never;
				flushSync();
			});
			expect(stopped).toBe(0);

			const resumed = requestedFramesAfter(() => {
				storeGame.state = null;
				flushSync();
			});
			expect(resumed).toBe(2);
		});

		it("stays stopped on visible while off screen", () => {
			mockContext(fakeWebgl2().gl);
			render(ShopBackdrop, { props: {} });
			flushSync();
			setOnScreen(false);

			const raf = vi.mocked(requestAnimationFrame);
			raf.mockClear();
			document.dispatchEvent(new Event("visibilitychange"));

			expect(raf).not.toHaveBeenCalled();
		});

		it("disconnects the observer on destroy", () => {
			mockContext(fakeWebgl2().gl);
			const { unmount } = render(ShopBackdrop, { props: {} });
			flushSync();
			unmount();

			expect(disconnect).toHaveBeenCalled();
		});
	});

	it("draws one still frame at the fixed still time under reduced motion", () => {
		const fake = fakeWebgl2();
		mockContext(fake.gl);
		mockPaneBox();
		setReducedMotion(true);

		render(ShopBackdrop, { props: {} });
		flushSync();

		expect(fake.drawArrays).toHaveBeenCalledTimes(1);
		expect(requestAnimationFrame).not.toHaveBeenCalled();
		const poses = backdropCardPoses(BACKDROP_STILL_TIME_S, 864, 540);
		expect(Array.from(vectorValues(fake.uniform4fv, "uCards[0]") ?? [])).toEqual(
			Array.from(poses.cards)
		);
	});

	it("draws one still frame on a slow-update display", () => {
		const fake = fakeWebgl2();
		mockContext(fake.gl);
		setMatchingQueries(["(update: slow)"]);

		render(ShopBackdrop, { props: {} });
		flushSync();

		expect(fake.drawArrays).toHaveBeenCalledTimes(1);
		expect(requestAnimationFrame).not.toHaveBeenCalled();
	});

	it("draws at most 30 frames per second", () => {
		const fake = fakeWebgl2();
		mockContext(fake.gl);

		render(ShopBackdrop, { props: {} });
		flushSync();
		expect(frameCallback).not.toBeNull();

		frameCallback?.(1000);
		frameCallback?.(1010);
		frameCallback?.(1033);
		frameCallback?.(1034);
		frameCallback?.(1067);
		frameCallback?.(1068);

		expect(fake.drawArrays).toHaveBeenCalledTimes(3);
	});

	it("asks for the card uniforms and the optional card back texture", () => {
		const fake = fakeWebgl2();
		mockContext(fake.gl);

		render(ShopBackdrop, { props: {} });
		flushSync();

		const names = fake.getUniformLocation.mock.calls.map(([, name]) => name);
		expect(names).toEqual(
			expect.arrayContaining([
				"uBase",
				"uHint",
				"uShade",
				"uCardBack",
				"uHasCardBack",
				"uCardFaces",
				"uFaceCount",
				"uFaceMask",
				"uFaceUvRect",
				"uHole",
				"uHasHole",
				"uHoleCenter",
				"uHoleHalfSize",
				"uHoleRotation",
				"uHoleGlowRadius",
				"uHoleGlowStrength",
				"uOrbits[0]",
				"uFieldLineShare",
				"uFieldPhase",
				"uMid",
				"uCards[0]",
				"uCardMotion[0]",
				"uCardSize[0]"
			])
		);
		for (const removed of ["uAccent", "uDim", "uPixelSize", "uResolution", "uTime"]) {
			expect(names).not.toContain(removed);
		}
	});

	it("binds the back to unit 0 and the face atlas to unit 1", () => {
		const fake = fakeWebgl2();
		mockContext(fake.gl);

		render(ShopBackdrop, { props: {} });
		flushSync();

		expect(fake.gl.activeTexture).toHaveBeenCalledWith(fake.gl.TEXTURE0);
		expect(fake.gl.activeTexture).toHaveBeenCalledWith(fake.gl.TEXTURE1);
		expect(fake.uniform1i).toHaveBeenCalledWith(expect.objectContaining({ name: "uCardBack" }), 0);
		expect(fake.uniform1i).toHaveBeenCalledWith(expect.objectContaining({ name: "uCardFaces" }), 1);
	});

	it("binds the hole sprite to unit 2", () => {
		const fake = fakeWebgl2();
		const images = stubImages();
		mockContext(fake.gl);

		render(ShopBackdrop, { props: {} });
		flushSync();

		expect(fake.gl.activeTexture).toHaveBeenCalledWith(fake.gl.TEXTURE2);
		expect(fake.uniform1i).toHaveBeenCalledWith(expect.objectContaining({ name: "uHole" }), 2);
		images[2].onload?.();
		frameCallback?.(0);
		expect(uniformValues(fake.uniform1f, "uHasHole")).toEqual([1]);
	});

	it("sends the face body rect, orbit ellipses and hole state", () => {
		const fake = fakeWebgl2();
		const images = stubImages();
		mockContext(fake.gl);

		render(ShopBackdrop, { props: {} });
		flushSync();
		images[1].onload?.();
		frameCallback?.(0);

		const uv = fake.uniform4f.mock.calls
			.find(([location]) => (location as { name: string }).name === "uFaceUvRect")
			?.slice(1) as number[];
		expect(uv).toEqual([0, 0, 1, 1]);

		const orbits = vectorValues(fake.uniform4fv, "uOrbits[0]");
		expect(orbits).toHaveLength(4 * 4);
		expect(orbits?.[2]).toBeGreaterThan(0);
		expect(orbits?.[3]).toBeGreaterThan(0);

		const field = uniformValues(fake.uniform1f, "uFieldLineShare");
		expect(field.at(-1)).toBeCloseTo(0.45);
		const phase = uniformValues(fake.uniform1f, "uFieldPhase");
		expect(phase.length).toBeGreaterThan(0);
		const mid = fake.uniform3f.mock.calls.filter(
			([location]) => (location as { name: string }).name === "uMid"
		);
		expect(mid.length).toBeGreaterThan(0);

		const centers = fake.uniform2f.mock.calls.filter(
			([location]) => (location as { name: string }).name === "uHoleCenter"
		);
		expect(centers.length).toBeGreaterThan(0);
		expect(centers.at(-1)?.[1]).toBeGreaterThan(0);
	});

	it("loads the committed face atlas and reports the mask", () => {
		const fake = fakeWebgl2();
		const images = stubImages();
		mockContext(fake.gl);

		render(ShopBackdrop, { props: {} });
		flushSync();

		expect(images).toHaveLength(3);
		expect(images[1].src).toBe("/assets/cards/backdrop/faces.png");
		expect(images[2].src).toBe("/assets/cards/backdrop/black_hole.png");
		frameCallback?.(0);
		expect(uniformValues(fake.uniform1i, "uFaceMask")[0]).toBe(0);

		images[1].onload?.();
		frameCallback?.(1000);

		expect(uniformValues(fake.uniform1i, "uFaceMask").at(-1)).toBe(32767);
		expect(uniformValues(fake.uniform1i, "uFaceCount").at(-1)).toBe(15);
	});

	it("composes the per-face files when the atlas fails", () => {
		const fake = fakeWebgl2();
		const images = stubImages();
		const { drawImage } = mockContext(fake.gl);

		render(ShopBackdrop, { props: {} });
		flushSync();

		images[1].onerror?.();
		const fallback = images.slice(3);
		expect(fallback.map((image) => image.src)).toEqual(
			Array.from({ length: 10 }, (_, face) => `/assets/cards/${face}.png`)
		);

		frameCallback?.(0);
		for (const image of fallback) image.onload?.();
		frameCallback?.(1000);

		expect(drawImage).toHaveBeenCalledTimes(10);
		expect(uniformValues(fake.uniform1i, "uFaceMask").at(-1)).toBe(1023);
		expect(uniformValues(fake.uniform1i, "uFaceCount").at(-1)).toBe(10);
	});

	it("keeps a failed fallback face out of the mask", () => {
		const fake = fakeWebgl2();
		const images = stubImages();
		mockContext(fake.gl);

		render(ShopBackdrop, { props: {} });
		flushSync();

		images[1].onerror?.();
		const fallback = images.slice(3);
		fallback.forEach((image, face) => {
			if (face === 4) image.onerror?.();
			else image.onload?.();
		});
		frameCallback?.(0);

		expect(uniformValues(fake.uniform1i, "uFaceMask").at(-1)).toBe(1023 & ~(1 << 4));
	});

	it("keeps the procedural faces without a 2D atlas context", () => {
		const fake = fakeWebgl2();
		const images = stubImages();
		mockContext(fake.gl, { draw2d: false });

		render(ShopBackdrop, { props: {} });
		flushSync();
		images[1].onerror?.();
		frameCallback?.(0);

		expect(uniformValues(fake.uniform1i, "uFaceMask")).toEqual([0]);
	});

	it("does not upload trail samples while smear is disabled", () => {
		const fake = fakeWebgl2();
		mockContext(fake.gl);

		render(ShopBackdrop, { props: {} });
		flushSync();
		frameCallback?.(0);

		expect(vectorValues(fake.uniform4fv, "uTrail[0]")).toBeUndefined();
		expect(uniformValues(fake.uniform1f, "uTrailLimit")).toEqual([]);
	});

	it("sends one vec4 of card size, face and spare per card", () => {
		const fake = fakeWebgl2();
		mockContext(fake.gl);

		render(ShopBackdrop, { props: {} });
		flushSync();
		frameCallback?.(0);

		const size = vectorValues(fake.uniform4fv, "uCardSize[0]");
		expect(size).toHaveLength(11 * 4);
		expect(size?.[2]).toBeGreaterThanOrEqual(0);
		expect(size?.[2]).toBeLessThan(10);
	});

	it("uploads a transparent 1x1 texel before the image arrives", () => {
		const fake = fakeWebgl2();
		mockContext(fake.gl);

		render(ShopBackdrop, { props: {} });
		flushSync();
		frameCallback?.(0);

		const placeholder = fake.texImage2D.mock.calls.find((call) => call.length === 9);
		expect(placeholder).toBeTruthy();
		expect(placeholder?.[3]).toBe(1);
		expect(placeholder?.[4]).toBe(1);
		expect(uniformValues(fake.uniform1f, "uHasCardBack")).toEqual([0]);
	});

	it("uploads the card back and turns the shader flag on when it loads", () => {
		const fake = fakeWebgl2();
		const images = stubImages();
		mockContext(fake.gl);

		render(ShopBackdrop, { props: {} });
		flushSync();
		frameCallback?.(0);
		expect(uniformValues(fake.uniform1f, "uHasCardBack")).toEqual([0]);

		images[0].onload?.();
		frameCallback?.(1000);

		expect(uniformValues(fake.uniform1f, "uHasCardBack")).toEqual([0, 1]);
		expect(
			fake.texImage2D.mock.calls.some((call) => call.length === 6 && call[5] === images[0])
		).toBe(true);
	});

	it("keeps the procedural back when the image fails", () => {
		const fake = fakeWebgl2();
		const images = stubImages();
		mockContext(fake.gl);

		render(ShopBackdrop, { props: {} });
		flushSync();
		images[0].onerror?.();
		frameCallback?.(0);

		expect(uniformValues(fake.uniform1f, "uHasCardBack")).toEqual([0]);
	});

	it("repaints the still frame when the card back arrives late", () => {
		const fake = fakeWebgl2();
		const images = stubImages();
		mockContext(fake.gl);
		setReducedMotion(true);

		render(ShopBackdrop, { props: {} });
		flushSync();
		expect(fake.drawArrays).toHaveBeenCalledTimes(1);

		images[0].onload?.();

		expect(fake.drawArrays).toHaveBeenCalledTimes(2);
		expect(uniformValues(fake.uniform1f, "uHasCardBack")).toEqual([0, 1]);
	});

	it("falls back to the base color in CSS when WebGL2 is missing", () => {
		mockContext(null);

		const { container } = render(ShopBackdrop, { props: {} });
		flushSync();

		const host = container.querySelector<HTMLElement>(".shop-backdrop");
		const style = host?.getAttribute("style") ?? "";
		expect(style).toContain("rgb(22, 23, 29)");
		expect(style).not.toContain("rgb(44, 53, 77)");
		expect(style).not.toContain("gradient");
	});

	it("sends dim as the card shade, clamped to the maximum", () => {
		const fake = fakeWebgl2();
		mockContext(fake.gl);
		setReducedMotion(true);

		render(ShopBackdrop, { props: { dim: 0.9 } });
		flushSync();

		expect(uniformValues(fake.uniform1f, "uShade")).toEqual([0.5]);
	});

	it("sends a dim inside the range unchanged", () => {
		const fake = fakeWebgl2();
		mockContext(fake.gl);
		setReducedMotion(true);

		render(ShopBackdrop, { props: { dim: 0.15 } });
		flushSync();

		expect(uniformValues(fake.uniform1f, "uShade")).toEqual([0.15]);
	});

	it("renders at 0.6 CSS pixels on a 1x display", () => {
		mockContext(fakeWebgl2().gl);
		mockPaneBox(1440, 900);

		const { container } = render(ShopBackdrop, { props: {} });
		flushSync();

		const canvas = container.querySelector("canvas");
		expect(canvas?.width).toBe(864);
		expect(canvas?.height).toBe(540);
	});

	it("caps the backing store at the pixel ratio limit", () => {
		mockContext(fakeWebgl2().gl);
		vi.stubGlobal("devicePixelRatio", 3);
		mockPaneBox(1440, 900);

		const { container } = render(ShopBackdrop, { props: {} });
		flushSync();

		const canvas = container.querySelector("canvas");
		expect(canvas?.width).toBe(864);
		expect(canvas?.height).toBe(540);
	});

	it("cancels the loop, releases the context and deletes the texture on destroy", () => {
		const fake = fakeWebgl2();
		mockContext(fake.gl);

		const { unmount } = render(ShopBackdrop, { props: {} });
		flushSync();
		unmount();

		expect(cancelAnimationFrame).toHaveBeenCalled();
		expect(fake.deleteTexture).toHaveBeenCalled();
		expect(fake.loseContext).toHaveBeenCalled();
	});
});

describe("ShopBackdrop resize handling", () => {
	it("redraws the still frame after a resize reallocates the canvas", () => {
		const body = functionBody(backdropSource, "resize");
		const viewport = body.indexOf("context.viewport(0, 0, width, height);");
		const redraw = body.indexOf("draw(lastDrawSeconds);");
		expect(viewport).toBeGreaterThan(-1);
		expect(redraw).toBeGreaterThan(viewport);
	});

	it("remembers the last drawn time", () => {
		expect(functionBody(backdropSource, "draw")).toContain("lastDrawSeconds = timeSeconds;");
	});

	it("repaints on a window resize, including DPR changes", () => {
		const mounted = backdropSource.slice(backdropSource.indexOf("onMount("));
		expect(mounted).toContain('window.addEventListener("resize"');
	});

	it("removes the window resize listener on destroy", () => {
		expect(functionBody(backdropSource, "dispose")).toContain(
			'window.removeEventListener("resize"'
		);
	});
});

describe("ShopBackdrop pane anchoring", () => {
	it("uses the theme's base palette as the under-canvas color", () => {
		expect(backdropSource).toContain("style:background-color={baseCss}");
		expect(backdropSource).toContain("hexToCss(storeTheme.palette.homeBase)");
	});

	it("fixes the backdrop so scrolling never moves it off the pane", () => {
		const rule = ruleBody(backdropSource, ".shop-backdrop");
		expect(rule).toContain("position: fixed;");
		expect(rule).toContain("z-index: 0;");
		expect(rule).toContain("pointer-events: none;");
	});

	it("copies the pane rect onto the fixed host", () => {
		const body = functionBody(backdropSource, "place");
		expect(body).toContain("const pane = host?.parentElement;");
		expect(body).toContain("const box = pane.getBoundingClientRect();");
		for (const side of ["top", "left", "width", "height"]) {
			expect(body).toContain(`host.style.${side} = `);
		}
	});

	it("observes the pane, not the fixed host, for layout changes", () => {
		const mounted = backdropSource.slice(backdropSource.indexOf("onMount("));
		expect(mounted).toContain("resizeObserver.observe(pane)");
		expect(mounted).not.toContain("resizeObserver.observe(host)");
	});

	it("places the host against the pane on mount", () => {
		mockContext(fakeWebgl2().gl);
		vi.spyOn(HTMLElement.prototype, "getBoundingClientRect").mockReturnValue({
			top: 52,
			left: 192,
			right: 1280,
			bottom: 800,
			width: 1088,
			height: 748
		} as DOMRect);

		const { container } = render(ShopBackdrop, { props: {} });
		flushSync();

		const host = container.querySelector<HTMLElement>(".shop-backdrop");
		expect(host?.style.top).toBe("52px");
		expect(host?.style.left).toBe("192px");
		expect(host?.style.width).toBe("1088px");
		expect(host?.style.height).toBe("748px");
	});

	it("fills the pane with the base fallback when WebGL2 is missing", () => {
		mockContext(null);
		vi.spyOn(HTMLElement.prototype, "getBoundingClientRect").mockReturnValue({
			top: 52,
			left: 192,
			right: 1280,
			bottom: 800,
			width: 1088,
			height: 748
		} as DOMRect);

		const { container } = render(ShopBackdrop, { props: {} });
		flushSync();

		const host = container.querySelector<HTMLElement>(".shop-backdrop");
		expect(host?.style.width).toBe("1088px");
		expect(host?.style.height).toBe("748px");
		expect(host?.getAttribute("style")).toContain("rgb(22, 23, 29)");
	});

	it("stays hidden from assistive tech and pointer input", () => {
		expect(backdropSource).toContain('aria-hidden="true"');
		expect(ruleBody(backdropSource, ".shop-backdrop")).toContain("pointer-events: none;");
	});
});
