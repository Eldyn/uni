import { afterEach, describe, expect, it, vi } from "vitest";
import {
	BACKDROP_FACE_ATLAS,
	BACKDROP_FACE_CELL_ASPECT,
	BACKDROP_FACE_FULL_UV,
	BACKDROP_FACE_CELL_HEIGHT,
	BACKDROP_FACE_CELL_WIDTH,
	BACKDROP_FACE_DEFAULT_COUNT,
	BACKDROP_FACE_FALLBACK_COUNT,
	BACKDROP_FACE_MAX_COUNT,
	faceAtlasCellCount,
	loadCardFaceAtlas
} from "$lib/shop/cardFaceAtlas";
import { HOME_BACKGROUND_BASE_HEX } from "$lib/shaders/homePalette";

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
		width = 1290;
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

	it("documents the committed atlas and the fallback", () => {
		expect(BACKDROP_FACE_DEFAULT_COUNT).toBe(15);
		expect(BACKDROP_FACE_FALLBACK_COUNT).toBe(10);
		expect(BACKDROP_FACE_MAX_COUNT).toBe(30);
		expect(BACKDROP_FACE_CELL_ASPECT).toBeCloseTo(43 / 60);
		expect(BACKDROP_FACE_ATLAS).toBe("/assets/cards/backdrop/faces.png");
		expect(BACKDROP_FACE_CELL_ASPECT).toBeCloseTo(43 / 60);
		expect(BACKDROP_FACE_FULL_UV).toEqual([0, 0, 1, 1]);
		expect(BACKDROP_FACE_CELL_WIDTH).toBe(43);
		expect(BACKDROP_FACE_CELL_HEIGHT).toBe(60);
	});

	it("derives the cell count from the atlas dimensions", () => {
		expect(faceAtlasCellCount(1290, 120)).toBe(15);
		expect(faceAtlasCellCount(860, 120)).toBe(10);
		expect(faceAtlasCellCount(430, 120)).toBe(5);
		expect(faceAtlasCellCount(120, 120)).toBe(1);
		expect(faceAtlasCellCount(0, 120)).toBe(0);
		expect(faceAtlasCellCount(1290, 0)).toBe(0);
		expect(faceAtlasCellCount(129000, 120)).toBe(BACKDROP_FACE_MAX_COUNT);
	});

	it("loads the committed atlas and derives fifteen cells", () => {
		const images = stubImages();
		const fake = fakeContext();
		const onReady = vi.fn();

		const handle = loadCardFaceAtlas(fake.gl, onReady);

		expect(images).toHaveLength(1);
		expect(images[0].src).toBe(BACKDROP_FACE_ATLAS);
		expect(handle.count).toBe(0);
		expect(handle.mask).toBe(0);
		expect(handle.ready).toBe(false);

		const placeholder = fake.texImage2D.mock.calls.find((call) => call.length === 9);
		expect(placeholder?.[3]).toBe(1);
		expect(placeholder?.[4]).toBe(1);

		images[0].onload?.();

		expect(handle.count).toBe(15);
		expect(handle.uvRect).toEqual(BACKDROP_FACE_FULL_UV);
		expect(handle.mask).toBe((1 << 15) - 1);
		expect(handle.ready).toBe(true);
		expect(onReady).toHaveBeenCalledTimes(1);
		expect(fake.texImage2D.mock.calls.some((call) => call[5] === images[0])).toBe(true);
	});

	it("composes the ten fallback files when the atlas has zero size", () => {
		const images = stubImages();
		const { canvas, drawImage } = fakeCanvas();
		const fake = fakeContext();
		const onReady = vi.fn();

		const handle = loadCardFaceAtlas(fake.gl, onReady, { makeCanvas: () => canvas });
		images[0].width = 0;
		images[0].height = 0;
		images[0].onload?.();

		const fallback = images.slice(1);
		expect(handle.count).toBe(BACKDROP_FACE_FALLBACK_COUNT);
		expect(handle.uvRect).toEqual([0, 0, 1, 1]);
		expect(canvas.width).toBe(BACKDROP_FACE_FALLBACK_COUNT * BACKDROP_FACE_CELL_WIDTH);
		expect(canvas.height).toBe(BACKDROP_FACE_CELL_HEIGHT);
		expect(fallback.map((image) => image.src)).toEqual(
			Array.from({ length: BACKDROP_FACE_FALLBACK_COUNT }, (_, face) => `/assets/cards/${face}.png`)
		);

		fallback[3].onload?.();

		expect(drawImage).toHaveBeenCalledWith(fallback[3], 3 * BACKDROP_FACE_CELL_WIDTH, 0);
		expect(handle.mask).toBe(1 << 3);
		expect(onReady).toHaveBeenCalledTimes(1);
	});

	it("composes the fallback when the atlas request fails", () => {
		const images = stubImages();
		const { canvas } = fakeCanvas();
		const fake = fakeContext();

		const handle = loadCardFaceAtlas(fake.gl, () => {}, { makeCanvas: () => canvas });
		images[0].onerror?.();

		const fallback = images.slice(1);
		expect(fallback).toHaveLength(BACKDROP_FACE_FALLBACK_COUNT);
		for (const image of fallback) image.onload?.();

		expect(handle.count).toBe(BACKDROP_FACE_FALLBACK_COUNT);
		expect(handle.mask).toBe((1 << BACKDROP_FACE_FALLBACK_COUNT) - 1);
	});

	it("keeps a failed fallback face out of the mask", () => {
		const images = stubImages();
		const { canvas } = fakeCanvas();
		const fake = fakeContext();

		const handle = loadCardFaceAtlas(fake.gl, () => {}, {
			atlasUrl: null,
			makeCanvas: () => canvas
		});

		expect(images).toHaveLength(BACKDROP_FACE_FALLBACK_COUNT);
		for (let face = 0; face < BACKDROP_FACE_FALLBACK_COUNT; face += 1) {
			if (face === 4) images[face].onerror?.();
			else images[face].onload?.();
		}

		expect(handle.mask).toBe(((1 << BACKDROP_FACE_FALLBACK_COUNT) - 1) & ~(1 << 4));
		expect(handle.ready).toBe(true);
	});

	it("fills enclosed face holes so the back shares the front silhouette", () => {
		const images = stubImages();
		const fake = fakeContext();
		const width = 86;
		const height = 120;
		const data = new Uint8ClampedArray(width * height * 4);
		for (let index = 0; index < width * height; index += 1) {
			data[index * 4] = 44;
			data[index * 4 + 1] = 53;
			data[index * 4 + 2] = 77;
			data[index * 4 + 3] = 255;
		}
		// A transparent margin and one enclosed glyph hole.
		for (let row = 0; row < height; row += 1) data[row * width * 4 + 3] = 0;
		for (let column = 40; column <= 41; column += 1) {
			for (let row = 40; row <= 41; row += 1) {
				data[(row * width + column) * 4 + 3] = 0;
			}
		}
		const imageData = { width, height, data } as ImageData;
		const context = {
			drawImage: vi.fn(),
			getImageData: vi.fn(() => imageData),
			putImageData: vi.fn()
		} as unknown as CanvasRenderingContext2D;
		const canvas = {
			width: 0,
			height: 0,
			getContext: vi.fn(() => context)
		} as unknown as HTMLCanvasElement;

		loadCardFaceAtlas(fake.gl, () => {}, { makeCanvas: () => canvas });
		images[0].onload?.();

		const base = [
			(HOME_BACKGROUND_BASE_HEX >> 16) & 255,
			(HOME_BACKGROUND_BASE_HEX >> 8) & 255,
			HOME_BACKGROUND_BASE_HEX & 255
		];
		const holeIndex = (40 * width + 40) * 4;
		expect(Array.from(data.slice(holeIndex, holeIndex + 4))).toEqual([...base, 255]);
		// The exterior margin stays transparent.
		expect(data[3]).toBe(0);
		expect(context.putImageData).toHaveBeenCalled();
		expect(fake.texImage2D.mock.calls.some((call) => call[5] === canvas)).toBe(true);
	});

	it("derives a custom atlas count from its dimensions", () => {
		const images = stubImages();
		const fake = fakeContext();

		const handle = loadCardFaceAtlas(fake.gl, () => {}, { atlasUrl: "/custom/atlas.png" });

		expect(images[0].src).toBe("/custom/atlas.png");
		images[0].width = 860;
		images[0].height = 120;
		images[0].onload?.();

		expect(handle.count).toBe(10);
		expect(handle.mask).toBe((1 << 10) - 1);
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

		expect(handle.count).toBe(0);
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

		expect(handle.count).toBe(0);
		expect(handle.mask).toBe(0);
		expect(onReady).not.toHaveBeenCalled();
		expect(fake.deleteTexture).toHaveBeenCalledTimes(1);
	});
});
