import { describe, it, expect, beforeAll, afterAll, beforeEach, vi } from "vitest";
import { readFileSync, existsSync } from "node:fs";
import { inflateSync } from "node:zlib";
import { resolve } from "node:path";
import {
	PersistentFaceStore,
	createMemoryFaceStoreBackend
} from "$components/game/three/atlasFaceStore";
import {
	CARD_COLOR_MAP,
	GLYPH_MIN_CONTRAST,
	NEUTRAL_CARD_COLORS,
	glyphInkFor,
	whiteContrastOn
} from "$lib/palette";

const SKIN = "uni:card_face_midnight";
const BASE_VALUE_FACES = [
	"0",
	"1",
	"2",
	"3",
	"4",
	"5",
	"6",
	"7",
	"8",
	"9",
	"skip",
	"reverse",
	"+2"
];
const PNG_SIGNATURE = [0x89, 0x50, 0x4e, 0x47];

// INFO: only the base deck ships glyph files; a skin has none, as a skin
//  without a glyph must keep its own look.
vi.mock("$lib/cards/skinPaths", async (importOriginal) => {
	const original = await importOriginal<typeof import("$lib/cards/skinPaths")>();
	return {
		...original,
		glyphUrlCandidates: (value: string, skinId: string | null | undefined) =>
			skinId ? [] : [`/assets/cards/glyph/${value}.png`]
	};
});

type AtlasModule = typeof import("$components/game/three/cardFaceAtlas");
type CardFaceKey = AtlasModule["CardFaceKey"];

/** Path of one shipped glyph PNG. */
function glyphPath(value: string): string {
	return resolve(__dirname, `../../../../public/assets/cards/glyph/${value}.png`);
}

/**
 * The alpha plane of a shipped glyph PNG: 8-bit RGBA, every filter type. The
 * assets are tiny and fixed, so a decoder here is cheaper than a dependency.
 */
function pngAlpha(bytes: Buffer): { width: number; height: number; alpha: Uint8Array } {
	let offset = 8;
	let width = 0;
	let height = 0;
	let bitDepth = 0;
	let colorType = 0;
	const chunks: Buffer[] = [];
	while (offset < bytes.length) {
		const length = bytes.readUInt32BE(offset);
		const type = bytes.toString("ascii", offset + 4, offset + 8);
		const data = bytes.subarray(offset + 8, offset + 8 + length);
		if (type === "IHDR") {
			width = data.readUInt32BE(0);
			height = data.readUInt32BE(4);
			bitDepth = data[8];
			colorType = data[9];
		}
		if (type === "IDAT") chunks.push(data);
		offset += 12 + length;
	}
	if (bitDepth !== 8 || colorType !== 6) {
		throw new Error(`glyph PNG is not 8-bit RGBA (depth ${bitDepth}, type ${colorType})`);
	}
	const raw = inflateSync(Buffer.concat(chunks));
	const channels = 4;
	const stride = width * channels;
	const pixels = Buffer.alloc(width * height * channels);
	let previous = Buffer.alloc(stride);
	for (let y = 0; y < height; y += 1) {
		const filter = raw[y * (stride + 1)];
		const line = raw.subarray(y * (stride + 1) + 1, y * (stride + 1) + 1 + stride);
		const current = Buffer.alloc(stride);
		for (let x = 0; x < stride; x += 1) {
			const left = x >= channels ? current[x - channels] : 0;
			const above = previous[x];
			const upperLeft = x >= channels ? previous[x - channels] : 0;
			let value = line[x];
			if (filter === 1) value += left;
			else if (filter === 2) value += above;
			else if (filter === 3) value += (left + above) >> 1;
			else if (filter === 4) {
				const pa = Math.abs(above - upperLeft);
				const pb = Math.abs(left - upperLeft);
				const pc = Math.abs(left + above - 2 * upperLeft);
				value += pa <= pb && pa <= pc ? left : pb <= pc ? above : upperLeft;
			}
			current[x] = value & 255;
		}
		current.copy(pixels, y * stride);
		previous = current;
	}
	const alpha = new Uint8Array(width * height);
	for (let index = 0; index < width * height; index += 1) {
		alpha[index] = pixels[index * channels + 3];
	}
	return { width, height, alpha };
}

/** Every colour a bake pushed through `fillRect`, in draw order. */
const fillColors: string[] = [];
const ctxByCanvas = new WeakMap<HTMLCanvasElement, CanvasRenderingContext2D>();

function createFakeContext(canvas: HTMLCanvasElement): CanvasRenderingContext2D {
	const ctx = {
		canvas,
		globalCompositeOperation: "source-over",
		fillStyle: "#000000",
		clearRect: () => {},
		drawImage: () => {},
		fillRect() {
			fillColors.push(String(ctx.fillStyle));
		},
		getImageData: (_x: number, _y: number, width: number, height: number) => ({
			data: new Uint8ClampedArray(width * height * 4),
			width,
			height
		}),
		putImageData: () => {}
	};
	return ctx as unknown as CanvasRenderingContext2D;
}

let atlas: AtlasModule;

beforeAll(async () => {
	vi.spyOn(HTMLCanvasElement.prototype, "getContext").mockImplementation(function (
		this: HTMLCanvasElement,
		contextId: string
	) {
		// INFO: the atlas import also reaches the WebGL capability probe, which
		//  must not receive this 2D fake.
		if (contextId !== "2d") return null;
		let ctx = ctxByCanvas.get(this);
		if (!ctx) {
			ctx = createFakeContext(this);
			ctxByCanvas.set(this, ctx);
		}
		return ctx;
	} as unknown as HTMLCanvasElement["getContext"]);
	atlas = await import("$components/game/three/cardFaceAtlas");
	atlas.setAtlasFaceStore(new PersistentFaceStore(createMemoryFaceStoreBackend()));
});

afterAll(() => {
	vi.restoreAllMocks();
});

beforeEach(() => {
	fillColors.length = 0;
});

describe("glyph asset files", () => {
	it("ships a PNG glyph layer for every base value face", () => {
		for (const value of BASE_VALUE_FACES) {
			const path = glyphPath(value);
			expect(existsSync(path), `glyph/${value}.png`).toBe(true);
			expect([...readFileSync(path).subarray(0, 4)]).toEqual(PNG_SIGNATURE);
		}
	});

	it("keeps only the centre glyph and no corner index counter", () => {
		// INFO: the corner index marks are also enclosed holes. The glyph layer
		//  is the centre symbol only, so no ink may sit in a 12px corner box.
		const CORNER = 12;
		for (const value of BASE_VALUE_FACES) {
			const { width, height, alpha } = pngAlpha(readFileSync(glyphPath(value)));
			let painted = 0;
			for (let y = 0; y < height; y += 1) {
				for (let x = 0; x < width; x += 1) {
					if (alpha[y * width + x] === 0) continue;
					painted += 1;
					const inCorner =
						(x < CORNER || x >= width - CORNER) && (y < CORNER || y >= height - CORNER);
					expect(inCorner, `${value}: ink at ${x},${y}`).toBe(false);
				}
			}
			expect(painted, `${value}: painted pixels`).toBeGreaterThan(100);
		}
	});

	it("keeps the glyph value list equal to the base value faces", () => {
		expect([...atlas.GLYPH_VALUES]).toEqual(BASE_VALUE_FACES);
	});

	it("ships no glyph for the jolly faces", () => {
		for (const value of ["jolly", "jolly_draw4"]) {
			expect(atlas.GLYPH_VALUES).not.toContain(value);
		}
	});
});

describe("glyph ink", () => {
	it("returns white on red and blue, the dark ink on green and yellow", () => {
		expect(glyphInkFor(CARD_COLOR_MAP.red)).toBe(NEUTRAL_CARD_COLORS.white);
		expect(glyphInkFor(CARD_COLOR_MAP.blue)).toBe(NEUTRAL_CARD_COLORS.white);
		expect(glyphInkFor(CARD_COLOR_MAP.green)).toBe(NEUTRAL_CARD_COLORS.black);
		expect(glyphInkFor(CARD_COLOR_MAP.yellow)).toBe(NEUTRAL_CARD_COLORS.black);
	});

	it("picks white only while it holds the minimum contrast", () => {
		for (const fill of Object.values(CARD_COLOR_MAP)) {
			const expected =
				whiteContrastOn(fill) >= GLYPH_MIN_CONTRAST
					? NEUTRAL_CARD_COLORS.white
					: NEUTRAL_CARD_COLORS.black;
			expect(glyphInkFor(fill)).toBe(expected);
		}
	});
});

describe("glyph layer in the bake", () => {
	it("draws the glyph in white between the tinted value and the border on red", async () => {
		await atlas.preloadCardArt();
		fillColors.length = 0;
		const key: CardFaceKey = { type: "red", value: "7", turned: false };

		atlas.getFaceTexture(key);

		const red = CARD_COLOR_MAP.red;
		expect(fillColors).toEqual([red, NEUTRAL_CARD_COLORS.white, red]);
	});

	it("draws the dark ink glyph on yellow, never white", async () => {
		await atlas.preloadCardArt();
		fillColors.length = 0;
		const key: CardFaceKey = { type: "yellow", value: "7", turned: false };

		atlas.getFaceTexture(key);

		const yellow = CARD_COLOR_MAP.yellow;
		expect(fillColors).toEqual([yellow, NEUTRAL_CARD_COLORS.black, yellow]);
		expect(fillColors).not.toContain(NEUTRAL_CARD_COLORS.white);
	});

	it("draws no glyph for a jolly face", async () => {
		await atlas.preloadCardArt();
		fillColors.length = 0;

		atlas.getFaceTexture({ type: "wild", value: "jolly", wildColor: "red", turned: false });

		expect(fillColors).not.toContain(NEUTRAL_CARD_COLORS.white);
		expect(fillColors).not.toContain(NEUTRAL_CARD_COLORS.black);
	});

	it("draws no glyph for a skin that ships none", async () => {
		await atlas.preloadCardArt(SKIN);
		fillColors.length = 0;
		const key: CardFaceKey = { type: "blue", value: "7", turned: false, skinId: SKIN };

		atlas.getFaceTexture(key);

		const blue = CARD_COLOR_MAP.blue;
		expect(fillColors).toEqual([blue, blue]);
	});
});
