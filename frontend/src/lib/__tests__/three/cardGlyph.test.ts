import { describe, it, expect, beforeAll, afterAll, beforeEach, vi } from "vitest";
import { readFileSync, existsSync } from "node:fs";
import { fileURLToPath } from "node:url";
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
const BASE_VALUE_FACES = ["0", "1", "2", "3", "4", "5", "6", "7", "8", "9", "skip", "reverse", "+2"];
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
		this: HTMLCanvasElement
	) {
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
			const path = fileURLToPath(
				new URL(`../../../../public/assets/cards/glyph/${value}.png`, import.meta.url)
			);
			expect(existsSync(path), `glyph/${value}.png`).toBe(true);
			expect([...readFileSync(path).subarray(0, 4)]).toEqual(PNG_SIGNATURE);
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
