import { afterEach, describe, expect, it, vi } from "vitest";
import { loadCardBackTexture } from "$lib/shop/cardBackTexture";

interface FakeImageInstance {
	onload: (() => void) | null;
	onerror: (() => void) | null;
	decoding: string;
	src: string;
	width: number;
	height: number;
}

function stubImages(): FakeImageInstance[] {
	const created: FakeImageInstance[] = [];
	class FakeImage {
		onload: (() => void) | null = null;
		onerror: (() => void) | null = null;
		decoding = "";
		src = "";
		width = 86;
		height = 120;
		constructor() {
			created.push(this);
		}
	}
	vi.stubGlobal("Image", FakeImage as unknown as typeof Image);
	return created;
}

function fakeContext() {
	const texImage2D = vi.fn();
	const texParameteri = vi.fn();
	const deleteTexture = vi.fn();
	const gl = {
		TEXTURE_2D: 3553,
		TEXTURE0: 33984,
		TEXTURE1: 33985,
		RGBA: 6408,
		UNSIGNED_BYTE: 5121,
		TEXTURE_MIN_FILTER: 10241,
		TEXTURE_MAG_FILTER: 10240,
		TEXTURE_WRAP_S: 10242,
		TEXTURE_WRAP_T: 10243,
		NEAREST: 9728,
		CLAMP_TO_EDGE: 33071,
		createTexture: vi.fn(() => ({ kind: "texture" })),
		activeTexture: vi.fn(),
		bindTexture: vi.fn(),
		texParameteri,
		texImage2D,
		deleteTexture
	} as unknown as WebGL2RenderingContext;
	return { gl, texImage2D, texParameteri, deleteTexture };
}

describe("loadCardBackTexture", () => {
	afterEach(() => {
		vi.unstubAllGlobals();
	});

	it("creates a NEAREST, clamp-to-edge texture with a 1x1 placeholder", () => {
		stubImages();
		const fake = fakeContext();

		const handle = loadCardBackTexture(fake.gl, () => {});

		expect(handle.texture).toEqual({ kind: "texture" });
		expect(handle.ready).toBe(false);
		const filters = fake.texParameteri.mock.calls.map(([, parameter, value]) => [parameter, value]);
		expect(filters).toEqual(
			expect.arrayContaining([
				[fake.gl.TEXTURE_MIN_FILTER, fake.gl.NEAREST],
				[fake.gl.TEXTURE_MAG_FILTER, fake.gl.NEAREST],
				[fake.gl.TEXTURE_WRAP_S, fake.gl.CLAMP_TO_EDGE],
				[fake.gl.TEXTURE_WRAP_T, fake.gl.CLAMP_TO_EDGE]
			])
		);
		const placeholder = fake.texImage2D.mock.calls.find((call) => call.length === 9);
		expect(placeholder).toBeTruthy();
		expect(placeholder?.[3]).toBe(1);
		expect(placeholder?.[4]).toBe(1);
	});

	it("uploads the sprite and reports ready on load", () => {
		const images = stubImages();
		const fake = fakeContext();
		const onReady = vi.fn();

		const handle = loadCardBackTexture(fake.gl, onReady);
		expect(images[0].src).toBe("/assets/cards/backdrop/back.png");

		images[0].onload?.();

		expect(handle.ready).toBe(true);
		expect(onReady).toHaveBeenCalledTimes(1);
		expect(
			fake.texImage2D.mock.calls.some((call) => call.length === 6 && call[5] === images[0])
		).toBe(true);
	});

	it("keeps the procedural fallback when the image fails", () => {
		const images = stubImages();
		const fake = fakeContext();
		const onReady = vi.fn();

		const handle = loadCardBackTexture(fake.gl, onReady);
		images[0].onerror?.();

		expect(handle.ready).toBe(false);
		expect(onReady).not.toHaveBeenCalled();
	});

	it("ignores a load that arrives after dispose", () => {
		const images = stubImages();
		const fake = fakeContext();

		const handle = loadCardBackTexture(fake.gl, () => {});
		handle.dispose();
		images[0].onload?.();

		expect(handle.ready).toBe(false);
		expect(fake.texImage2D).toHaveBeenCalledTimes(1);
	});

	it("deletes the texture on dispose", () => {
		stubImages();
		const fake = fakeContext();

		loadCardBackTexture(fake.gl, () => {}).dispose();

		expect(fake.deleteTexture).toHaveBeenCalledTimes(1);
	});

	it("keeps the procedural back when the image has zero size", () => {
		const images = stubImages();
		const fake = fakeContext();
		const onReady = vi.fn();

		const handle = loadCardBackTexture(fake.gl, onReady);
		images[0].width = 0;
		images[0].height = 0;
		images[0].onload?.();

		expect(handle.ready).toBe(false);
		expect(onReady).not.toHaveBeenCalled();
		expect(fake.texImage2D).toHaveBeenCalledTimes(1);
	});

	it("binds to the requested texture unit", () => {
		stubImages();
		const fake = fakeContext();

		loadCardBackTexture(fake.gl, () => {}, "/assets/cards/backdrop/back.png", 1);

		expect(fake.gl.activeTexture).toHaveBeenCalledWith(fake.gl.TEXTURE1);
	});

	it("survives an environment without Image", () => {
		vi.stubGlobal("Image", undefined);
		const fake = fakeContext();

		const handle = loadCardBackTexture(fake.gl, () => {});

		expect(handle.ready).toBe(false);
		expect(fake.texImage2D).toHaveBeenCalledTimes(1);
	});
});
