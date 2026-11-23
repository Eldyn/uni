import { afterEach, describe, expect, it, vi } from "vitest";
import {
	BACKDROP_FACE_ATLAS,
	BACKDROP_FACE_ATLAS_CELL_HEIGHT,
	BACKDROP_FACE_ATLAS_CELL_WIDTH,
	BACKDROP_FACE_CELL_HEIGHT,
	BACKDROP_FACE_CELL_WIDTH,
	BACKDROP_FACE_COUNT,
	BACKDROP_FACE_URLS,
	loadCardFaceAtlas
} from "$lib/shop/cardFaceAtlas";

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
		width = 860;
		height = 120;
		constructor() {
			created.push(this);
		}
	}
	vi.stubGlobal("Image", FakeImage as unknown as typeof Image);
	return created;
}

function fakeCanvas(withContext = true) {
	const drawImage = vi.fn();
	const canvas = {
		width: 0,
		height: 0,
		getContext: vi.fn((type: string) =>
			type === "2d" && withContext ? ({ drawImage } as unknown as CanvasRenderingContext2D) : null
		)
	} as unknown as HTMLCanvasElement;
	return { canvas, drawImage };
}

function fakeContext() {
	const texImage2D = vi.fn();
	const texParameteri = vi.fn();
	const deleteTexture = vi.fn();
	const activeTexture = vi.fn();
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
		createTexture: vi.fn(() => ({ kind: "atlas" })),
		activeTexture,
		bindTexture: vi.fn(),
		texParameteri,
		texImage2D,
		deleteTexture
	} as unknown as WebGL2RenderingContext;
	return { gl, texImage2D, texParameteri, activeTexture, deleteTexture };
}

describe("cardFaceAtlas", () => {
	afterEach(() => {
		vi.unstubAllGlobals();
	});

	it("names the committed atlas and the fallback files", () => {
		expect(BACKDROP_FACE_COUNT).toBe(10);
		expect(BACKDROP_FACE_ATLAS).toBe("/assets/cards/backdrop/faces.png");
		expect(BACKDROP_FACE_ATLAS_CELL_WIDTH).toBe(86);
		expect(BACKDROP_FACE_ATLAS_CELL_HEIGHT).toBe(120);
		expect(BACKDROP_FACE_URLS).toEqual(
			Array.from({ length: 10 }, (_, face) => `/assets/cards/${face}.png`)
		);
		expect(BACKDROP_FACE_CELL_WIDTH).toBe(43);
		expect(BACKDROP_FACE_CELL_HEIGHT).toBe(60);
	});

	it("loads the committed atlas as the primary source", () => {
		const images = stubImages();
		const fake = fakeContext();
		const onReady = vi.fn();

		const handle = loadCardFaceAtlas(fake.gl, onReady);

		expect(images).toHaveLength(1);
		expect(images[0].src).toBe(BACKDROP_FACE_ATLAS);
		expect(handle.mask).toBe(0);
		expect(handle.ready).toBe(false);

		const placeholder = fake.texImage2D.mock.calls.find((call) => call.length === 9);
		expect(placeholder?.[3]).toBe(1);
		expect(placeholder?.[4]).toBe(1);

		images[0].onload?.();

		expect(handle.mask).toBe((1 << BACKDROP_FACE_COUNT) - 1);
		expect(handle.ready).toBe(true);
		expect(onReady).toHaveBeenCalledTimes(1);
		expect(fake.texImage2D.mock.calls.some((call) => call[5] === images[0])).toBe(true);
	});

	it("composes the ten files when the atlas has zero size", () => {
		const images = stubImages();
		const { canvas, drawImage } = fakeCanvas();
		const fake = fakeContext();
		const onReady = vi.fn();

		const handle = loadCardFaceAtlas(fake.gl, onReady, { makeCanvas: () => canvas });
		images[0].width = 0;
		images[0].height = 0;
		images[0].onload?.();

		const fallback = images.slice(1);
		expect(canvas.width).toBe(BACKDROP_FACE_COUNT * BACKDROP_FACE_CELL_WIDTH);
		expect(canvas.height).toBe(BACKDROP_FACE_CELL_HEIGHT);
		expect(fallback.map((image) => image.src)).toEqual(BACKDROP_FACE_URLS);

		fallback[3].onload?.();

		expect(drawImage).toHaveBeenCalledWith(fallback[3], 3 * BACKDROP_FACE_CELL_WIDTH, 0);
		expect(handle.mask).toBe(1 << 3);
		expect(onReady).toHaveBeenCalledTimes(1);
		expect(fake.texImage2D.mock.calls.some((call) => call[5] === canvas)).toBe(true);
	});

	it("composes the ten files when the atlas request fails", () => {
		const images = stubImages();
		const { canvas } = fakeCanvas();
		const fake = fakeContext();

		const handle = loadCardFaceAtlas(fake.gl, () => {}, { makeCanvas: () => canvas });
		images[0].onerror?.();

		const fallback = images.slice(1);
		expect(fallback).toHaveLength(BACKDROP_FACE_COUNT);
		for (const image of fallback) image.onload?.();

		expect(handle.mask).toBe((1 << BACKDROP_FACE_COUNT) - 1);
	});

	it("keeps a failed fallback face out of the mask", () => {
		const images = stubImages();
		const { canvas } = fakeCanvas();
		const fake = fakeContext();

		const handle = loadCardFaceAtlas(fake.gl, () => {}, {
			atlasUrl: null,
			makeCanvas: () => canvas
		});

		expect(images.map((image) => image.src)).toEqual(BACKDROP_FACE_URLS);
		for (let face = 0; face < BACKDROP_FACE_COUNT; face += 1) {
			if (face === 4) images[face].onerror?.();
			else images[face].onload?.();
		}

		expect(handle.mask).toBe(((1 << BACKDROP_FACE_COUNT) - 1) & ~(1 << 4));
		expect(handle.ready).toBe(true);
	});

	it("loads a custom prebuilt atlas instead of the committed one", () => {
		const images = stubImages();
		const fake = fakeContext();

		const handle = loadCardFaceAtlas(fake.gl, () => {}, { atlasUrl: "/custom/atlas.png" });

		expect(images).toHaveLength(1);
		expect(images[0].src).toBe("/custom/atlas.png");

		images[0].onload?.();

		expect(handle.mask).toBe((1 << BACKDROP_FACE_COUNT) - 1);
		expect(fake.texImage2D.mock.calls.some((call) => call[5] === images[0])).toBe(true);
	});

	it("keeps the procedural fallback without a 2D context", () => {
		const images = stubImages();
		const { canvas } = fakeCanvas(false);
		const fake = fakeContext();

		const handle = loadCardFaceAtlas(fake.gl, () => {}, {
			atlasUrl: null,
			makeCanvas: () => canvas
		});

		expect(images).toHaveLength(0);
		expect(handle.mask).toBe(0);
		expect(handle.ready).toBe(false);
	});

	it("keeps the procedural fallback when Image is missing", () => {
		vi.stubGlobal("Image", undefined);
		const { canvas } = fakeCanvas();
		const fake = fakeContext();

		const handle = loadCardFaceAtlas(fake.gl, () => {}, { makeCanvas: () => canvas });

		expect(handle.mask).toBe(0);
		expect(handle.ready).toBe(false);
	});

	it("binds to the requested texture unit", () => {
		stubImages();
		const fake = fakeContext();

		loadCardFaceAtlas(fake.gl, () => {}, { unit: 1 });

		expect(fake.activeTexture).toHaveBeenCalledWith(fake.gl.TEXTURE1);
	});

	it("deletes the atlas and ignores late loads on dispose", () => {
		const images = stubImages();
		const fake = fakeContext();
		const onReady = vi.fn();

		const handle = loadCardFaceAtlas(fake.gl, onReady);
		handle.dispose();
		images[0].onload?.();

		expect(handle.mask).toBe(0);
		expect(onReady).not.toHaveBeenCalled();
		expect(fake.deleteTexture).toHaveBeenCalledTimes(1);
	});
});
