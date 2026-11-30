// jsdom has no 2D canvas, so the pixels here are a small software stand-in for
// the API the atlas uses. The bake runs for real; only `drawImage` of a card
// art PNG reads the skin's shipped colour instead of decoding the file. The
// layer plane's own multiply is done by hand, because it is a `MeshBasicMaterial`
// on a WebGL quad: a texel times the plane colour, which is the one multiply the
// DOM does through `TintedSprite`'s `background-blend-mode: multiply`.

import { afterAll, describe, expect, it, vi } from "vitest";
import { CARD_COLOR_MAP } from "$lib/palette";

const PAGE_SIZE = 2048;
const SKIN = "uni:card_face_midnight";
// INFO: decoded from the shipped PNGs — the base deck layers are pure white,
//       midnight's value and border art is #a5bfff over a #0a0f26 background.
const BASE_ART = "#ffffff";
const SKIN_ART = "#a5bfff";
const SKIN_BACKGROUND_ART = "#0a0f26";
/** The DOM measurement of midnight art under a red card (`TintedSprite`). */
const DOM_RED = "#7a2430";

type Pixel = [number, number, number, number];

const buffers = new WeakMap<HTMLCanvasElement, Uint8ClampedArray>();
const contextByCanvas = new WeakMap<HTMLCanvasElement, CanvasRenderingContext2D>();
const canvases: HTMLCanvasElement[] = [];

function parseHex(hex: string): [number, number, number] {
	const value = hex.replace("#", "");
	return [
		parseInt(value.slice(0, 2), 16),
		parseInt(value.slice(2, 4), 16),
		parseInt(value.slice(4, 6), 16)
	];
}

function toHex(rgb: readonly number[]): string {
	return `#${rgb
		.slice(0, 3)
		.map((channel) => Math.round(channel).toString(16).padStart(2, "0"))
		.join("")}`;
}

function bufferFor(canvas: HTMLCanvasElement): Uint8ClampedArray {
	let buffer = buffers.get(canvas);
	if (!buffer) {
		buffer = new Uint8ClampedArray(canvas.width * canvas.height * 4);
		buffers.set(canvas, buffer);
	}
	return buffer;
}

/** One compositing step on non-premultiplied RGBA, as the 2D canvas spec has it. */
function blend(dst: Uint8ClampedArray, offset: number, src: Pixel, op: string): void {
	const sa = src[3] / 255;
	const da = dst[offset + 3] / 255;
	if (op === "destination-in" || op === "source-in") {
		const alpha = sa * da;
		for (let channel = 0; channel < 3; channel += 1) {
			dst[offset + channel] = op === "source-in" ? src[channel] : dst[offset + channel];
		}
		dst[offset + 3] = Math.round(alpha * 255);
		return;
	}
	const alpha = op === "multiply" ? sa + da - sa * da : sa + da * (1 - sa);
	for (let channel = 0; channel < 3; channel += 1) {
		const back = dst[offset + channel];
		const source = src[channel];
		let premultiplied = source * sa + back * da * (1 - sa);
		if (op === "multiply") premultiplied = source * sa * (1 - da) + (source * back * sa * da) / 255;
		dst[offset + channel] = alpha === 0 ? 0 : premultiplied / alpha;
	}
	dst[offset + 3] = Math.round(alpha * 255);
}

interface ArtStub {
	__art: Pixel;
	width: number;
	height: number;
}

function fakeContext(canvas: HTMLCanvasElement): CanvasRenderingContext2D {
	const context = {
		canvas,
		fillStyle: "#000000",
		globalCompositeOperation: "source-over",
		clearRect: (x: number, y: number, w: number, h: number) => {
			const buffer = bufferFor(canvas);
			for (let row = y; row < y + h; row += 1) {
				buffer.fill(0, (row * canvas.width + x) * 4, (row * canvas.width + x + w) * 4);
			}
		},
		fillRect: (x: number, y: number, w: number, h: number) => {
			const buffer = bufferFor(canvas);
			const colour = parseHex(String(context.fillStyle));
			const source: Pixel = [colour[0], colour[1], colour[2], 255];
			for (let row = y; row < y + h; row += 1) {
				for (let column = x; column < x + w; column += 1) {
					blend(
						buffer,
						(row * canvas.width + column) * 4,
						source,
						context.globalCompositeOperation
					);
				}
			}
		},
		drawImage: (
			source: HTMLCanvasElement | ArtStub,
			dx: number,
			dy: number,
			dw: number,
			dh: number
		) => {
			const buffer = bufferFor(canvas);
			const fromCanvas = contextByCanvas.has(source as HTMLCanvasElement)
				? (source as HTMLCanvasElement)
				: null;
			const fromArt = (source as ArtStub).__art;
			const sourceBuffer = fromCanvas ? bufferFor(fromCanvas) : null;
			for (let row = 0; row < dh; row += 1) {
				for (let column = 0; column < dw; column += 1) {
					let pixel: Pixel;
					if (sourceBuffer) {
						const at = (row * fromCanvas!.width + column) * 4;
						pixel = [
							sourceBuffer[at],
							sourceBuffer[at + 1],
							sourceBuffer[at + 2],
							sourceBuffer[at + 3]
						];
					} else {
						pixel = fromArt;
					}
					blend(
						buffer,
						((dy + row) * canvas.width + dx + column) * 4,
						pixel,
						context.globalCompositeOperation
					);
				}
			}
		},
		getImageData: (x: number, y: number, w: number, h: number) => {
			const buffer = bufferFor(canvas);
			const data = new Uint8ClampedArray(w * h * 4);
			for (let row = 0; row < h; row += 1) {
				const from = (row * canvas.width + x) * 4;
				data.set(buffer.subarray(from, from + w * 4), row * w * 4);
			}
			return { data, width: w, height: h };
		},
		putImageData: () => {}
	};
	return context as unknown as CanvasRenderingContext2D;
}

function artColourFor(url: string): Pixel {
	const name = url.slice(url.lastIndexOf("/") + 1).replace(".png", "");
	const skinned = url.includes("/skins/");
	const hex = !skinned ? BASE_ART : name === "background" ? SKIN_BACKGROUND_ART : SKIN_ART;
	const [r, g, b] = parseHex(hex);
	return [r, g, b, 255];
}

class ImageStub {
	crossOrigin = "";
	__art: Pixel = [255, 255, 255, 255];
	onload: (() => void) | null = null;
	decode(): Promise<void> {
		return Promise.resolve();
	}
	set src(value: string) {
		this.__art = artColourFor(value);
		queueMicrotask(() => this.onload?.());
	}
}

class BlobStub {
	readonly url: string;
	constructor(parts: Array<{ __url: string }>) {
		this.url = parts[0]?.__url ?? "";
	}
}

Object.defineProperty(navigator, "userAgent", {
	value: "Mozilla/5.0 (unit test)",
	configurable: true
});

vi.spyOn(HTMLCanvasElement.prototype, "getContext").mockImplementation(function (
	this: HTMLCanvasElement,
	contextId: string
) {
	// INFO: the atlas import also reaches the WebGL capability probe, which
	//  must not receive this 2D fake.
	if (contextId !== "2d") return null;
	if (!contextByCanvas.has(this)) {
		canvases.push(this);
		contextByCanvas.set(this, fakeContext(this));
	}
	return contextByCanvas.get(this) as unknown as CanvasRenderingContext2D;
} as HTMLCanvasElement["getContext"]);

vi.stubGlobal("fetch", async (url: string) => ({
	ok: true,
	headers: { get: () => "image/png" },
	arrayBuffer: async () => ({ __url: String(url) })
}));
vi.stubGlobal("Blob", BlobStub);
vi.stubGlobal("Image", ImageStub);

const originalCreateObjectUrl = URL.createObjectURL;
const originalRevokeObjectUrl = URL.revokeObjectURL;
URL.createObjectURL = ((blob: BlobStub) => blob.url) as typeof URL.createObjectURL;
URL.revokeObjectURL = (() => {}) as typeof URL.revokeObjectURL;

const { getFaceTexture, getLayerTexture, preloadCardArt } =
	await import("$components/game/three/cardFaceAtlas");
type AtlasEntry = Awaited<ReturnType<typeof getFaceTexture>>;

afterAll(() => {
	URL.createObjectURL = originalCreateObjectUrl;
	URL.revokeObjectURL = originalRevokeObjectUrl;
	vi.unstubAllGlobals();
	vi.restoreAllMocks();
});

/** The atlas texel a plane samples for `entry`. */
function bakedPixel(entry: AtlasEntry): Pixel {
	const page = canvases.filter((canvas) => canvas.width === PAGE_SIZE)[entry.page];
	const buffer = bufferFor(page);
	const x = Math.round(entry.u0 * PAGE_SIZE);
	const y = Math.round((1 - entry.v1) * PAGE_SIZE);
	const at = (y * PAGE_SIZE + x) * 4;
	return [buffer[at], buffer[at + 1], buffer[at + 2], buffer[at + 3]];
}

/** What `MeshBasicMaterial` draws for that texel: the map times the plane colour. */
function planePixel(entry: AtlasEntry, colour: string): Pixel {
	const [r, g, b, a] = bakedPixel(entry);
	const tint = parseHex(colour);
	return [
		Math.round((r * tint[0]) / 255),
		Math.round((g * tint[1]) / 255),
		Math.round((b * tint[2]) / 255),
		a
	];
}

function channelsNear(
	actual: readonly number[],
	expected: readonly number[],
	tolerance = 2
): boolean {
	return actual
		.slice(0, 3)
		.every((channel, index) => Math.abs(channel - expected[index]) <= tolerance);
}

describe("layered card face tint", () => {
	it("draws a skinned layer card in the card colour exactly once", async () => {
		await preloadCardArt(SKIN, null);

		const key = { type: "red", value: "5", turned: false, skinId: SKIN };
		const border = getLayerTexture("border", key);

		// The bake keeps the skin's own art: the plane's material is the only
		// place the card colour enters, so the drawn pixel is art x colour.
		expect(toHex(bakedPixel(border))).toBe(SKIN_ART);
		expect(channelsNear(planePixel(border, CARD_COLOR_MAP.red), parseHex(DOM_RED))).toBe(true);
	});

	it("draws a second card colour and a second skin once as well", async () => {
		await preloadCardArt(SKIN, null);
		await preloadCardArt("uni:card_face_unknown", null);

		const green = getLayerTexture("border", {
			type: "green",
			value: "5",
			turned: false,
			skinId: SKIN
		});
		const fallback = getLayerTexture("border", {
			type: "red",
			value: "5",
			turned: false,
			skinId: "uni:card_face_unknown"
		});

		expect(toHex(bakedPixel(green))).toBe(SKIN_ART);
		expect(toHex(planePixel(green, CARD_COLOR_MAP.green))).toBe("#308042");

		// A skin the catalogue does not ship falls back to the white base art.
		expect(toHex(bakedPixel(fallback))).toBe(BASE_ART);
		expect(toHex(planePixel(fallback, CARD_COLOR_MAP.red))).toBe(CARD_COLOR_MAP.red);
	});

	it("draws an unskinned layer card in the card colour exactly once", async () => {
		await preloadCardArt();

		const key = { type: "red", value: "5", turned: false };
		const border = getLayerTexture("border", key);

		expect(toHex(bakedPixel(border))).toBe(BASE_ART);
		expect(toHex(planePixel(border, CARD_COLOR_MAP.red))).toBe(CARD_COLOR_MAP.red);
	});

	it("keeps the baked composite face in the card colour", async () => {
		await preloadCardArt();

		const composite = getFaceTexture({ type: "red", value: "6", turned: false });

		expect(toHex(bakedPixel(composite))).toBe(CARD_COLOR_MAP.red);
	});
});
