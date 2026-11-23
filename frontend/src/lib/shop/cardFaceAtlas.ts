/**
 * @file cardFaceAtlas.ts
 * @brief The face texture for the Shop backdrop: the committed action atlas,
 * or a runtime composition of the base deck art if that atlas fails. The
 * shader maps palette colours and alpha onto the two home colours, so missing
 * faces fall back to a procedural face and a failed atlas never fails the
 * backdrop.
 */

/**
 * Committed atlas: one row of 86x120 cells, values 0..9, skip, reverse, +4,
 * +2 and blank, painted in the final palette. The cell count is derived from
 * the image width: cellWidth = height * 43/60, count = width / cellWidth.
 */
import { HOME_BACKGROUND_BASE_HEX, HOME_BACKGROUND_HINT_HEX } from "$lib/shaders/homePalette";

export const BACKDROP_FACE_ATLAS = "/assets/cards/backdrop/faces.png";
export const BACKDROP_FACE_CELL_ASPECT = 43 / 60;

/** Face count before the atlas loads; matches the committed 1290x120 file. */
export const BACKDROP_FACE_DEFAULT_COUNT = 15;

/**
 * The backdrop samples the whole 86x120 cell so the card's frame, corner
 * pips and artwork are all present. The sprite alpha is the coverage, so the
 * transparent margin stays void and never becomes a filled band.
 */
export const BACKDROP_FACE_FULL_UV: readonly [number, number, number, number] = [0, 0, 1, 1];

/** Fallback composition: the ten base-deck value files. */
export const BACKDROP_FACE_FALLBACK_COUNT = 10;
export const BACKDROP_FACE_URLS: readonly string[] = Array.from(
	{ length: BACKDROP_FACE_FALLBACK_COUNT },
	(_, face) => `/assets/cards/${face}.png`
);
export const BACKDROP_FACE_CELL_WIDTH = 43;
export const BACKDROP_FACE_CELL_HEIGHT = 60;

/** Bits available in the shader's uFaceMask. */
export const BACKDROP_FACE_MAX_COUNT = 30;

/**
 * Cells in one atlas row, derived from its dimensions. The atlas height is
 * the cell height and the cell width follows the 43:60 card aspect.
 */
export function faceAtlasCellCount(width: number, height: number): number {
	if (!(width > 0) || !(height > 0)) return 0;
	const cellWidth = height * BACKDROP_FACE_CELL_ASPECT;
	return Math.min(BACKDROP_FACE_MAX_COUNT, Math.max(1, Math.round(width / cellWidth)));
}

export interface CardFaceAtlas {
	readonly texture: WebGLTexture | null;
	/** Cells in the loaded row, 0 until the atlas or a fallback lands. */
	readonly count: number;
	/** Body sub-rect inside one cell: u0, v0, du, dv. */
	readonly uvRect: readonly [number, number, number, number];
	/** Bit i is set when face i is available; the shader falls back when clear. */
	readonly mask: number;
	readonly ready: boolean;
	dispose(): void;
}

export interface CardFaceAtlasOptions {
	/** Texture unit the atlas is bound to. */
	unit?: number;
	/** Pass null to skip the committed atlas and compose the fallback files. */
	atlasUrl?: string | null;
	urls?: readonly string[];
	makeCanvas?: () => HTMLCanvasElement | null;
}

function defaultCanvas(): HTMLCanvasElement | null {
	return typeof document === "undefined" ? null : document.createElement("canvas");
}

function newImage(): HTMLImageElement | null {
	return typeof Image === "undefined" ? null : new Image();
}

/**
 * Creates a NEAREST-filtered texture holding one row of faces.
 *
 * The committed atlas is loaded first and its cell count derived from the
 * image. If it errors or reports a zero size, the ten base-deck files are
 * composed into a row instead; a single broken fallback file only clears that
 * face's bit, so only cards showing that value use the procedural face.
 */
export function loadCardFaceAtlas(
	gl: WebGL2RenderingContext,
	onReady: () => void,
	options: CardFaceAtlasOptions = {}
): CardFaceAtlas {
	const unit = options.unit ?? 1;
	const urls = options.urls ?? BACKDROP_FACE_URLS;
	const atlasUrl = options.atlasUrl === undefined ? BACKDROP_FACE_ATLAS : options.atlasUrl;
	const makeCanvas = options.makeCanvas ?? defaultCanvas;

	const texture = gl.createTexture();
	const images: HTMLImageElement[] = [];
	let count = 0;
	let uvRect: readonly [number, number, number, number] = BACKDROP_FACE_FULL_UV;
	let mask = 0;
	let disposed = false;
	let fallbackStarted = false;

	const upload = (source: TexImageSource) => {
		gl.activeTexture(gl.TEXTURE0 + unit);
		gl.bindTexture(gl.TEXTURE_2D, texture);
		gl.texImage2D(gl.TEXTURE_2D, 0, gl.RGBA, gl.RGBA, gl.UNSIGNED_BYTE, source);
	};

	if (texture) {
		gl.activeTexture(gl.TEXTURE0 + unit);
		gl.bindTexture(gl.TEXTURE_2D, texture);
		gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, gl.NEAREST);
		gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MAG_FILTER, gl.NEAREST);
		gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_S, gl.CLAMP_TO_EDGE);
		gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_T, gl.CLAMP_TO_EDGE);
		gl.texImage2D(gl.TEXTURE_2D, 0, gl.RGBA, 1, 1, 0, gl.RGBA, gl.UNSIGNED_BYTE, new Uint8Array(4));
	}

	const handle: CardFaceAtlas = {
		get texture() {
			return texture;
		},
		get count() {
			return count;
		},
		get uvRect() {
			return uvRect;
		},
		get mask() {
			return mask;
		},
		get ready() {
			return mask !== 0;
		},
		dispose() {
			disposed = true;
			for (const image of images) {
				image.onload = null;
				image.onerror = null;
			}
			if (texture) gl.deleteTexture(texture);
		}
	};

	if (!texture) return handle;

	/**
	 * Fill the transparent holes enclosed by the painted card (the glyph
	 * cutouts and the inner frame gap) with the base colour, so the cell alpha
	 * becomes the outer card silhouette. The exterior margin and corner
	 * notches stay transparent. The back samples this alpha to share the front
	 * silhouette and let the glow through the same corner cutouts.
	 */
	const fillCellSilhouette = (
		canvas: HTMLCanvasElement,
		x: number,
		width: number,
		height: number
	): void => {
		const context = canvas.getContext("2d");
		if (!context) return;
		let image: ImageData;
		try {
			image = context.getImageData(x, 0, width, height);
		} catch {
			// WARN: an unreadable canvas keeps the source alpha; the backdrop still runs.
			return;
		}
		const data = image.data;
		const total = width * height;
		const exterior = new Uint8Array(total);
		const queue: number[] = [];
		const visit = (index: number): void => {
			if (exterior[index] || data[index * 4 + 3] >= 128) return;
			exterior[index] = 1;
			queue.push(index);
		};
		for (let column = 0; column < width; column += 1) {
			visit(column);
			visit((height - 1) * width + column);
		}
		for (let row = 0; row < height; row += 1) {
			visit(row * width);
			visit(row * width + width - 1);
		}
		while (queue.length > 0) {
			const index = queue.pop() as number;
			const column = index % width;
			const row = Math.floor(index / width);
			if (column > 0) visit(index - 1);
			if (column < width - 1) visit(index + 1);
			if (row > 0) visit(index - width);
			if (row < height - 1) visit(index + width);
		}
		const base = [
			(HOME_BACKGROUND_BASE_HEX >> 16) & 255,
			(HOME_BACKGROUND_BASE_HEX >> 8) & 255,
			HOME_BACKGROUND_BASE_HEX & 255
		];
		for (let index = 0; index < total; index += 1) {
			if (!exterior[index] && data[index * 4 + 3] < 128) {
				data[index * 4] = base[0];
				data[index * 4 + 1] = base[1];
				data[index * 4 + 2] = base[2];
				data[index * 4 + 3] = 255;
			}
		}
		context.putImageData(image, x, 0);
	};

	/** The runtime fallback is grayscale; paint it in the two home colours. */
	const quantizePalette = (canvas: HTMLCanvasElement, x: number, width: number): void => {
		const context = canvas.getContext("2d");
		if (!context) return;
		const base = [
			(HOME_BACKGROUND_BASE_HEX >> 16) & 255,
			(HOME_BACKGROUND_BASE_HEX >> 8) & 255,
			HOME_BACKGROUND_BASE_HEX & 255
		];
		const hint = [
			(HOME_BACKGROUND_HINT_HEX >> 16) & 255,
			(HOME_BACKGROUND_HINT_HEX >> 8) & 255,
			HOME_BACKGROUND_HINT_HEX & 255
		];
		let pixels: ImageData;
		try {
			pixels = context.getImageData(x, 0, width, canvas.height);
		} catch {
			// WARN: an unreadable canvas keeps the source art; the backdrop still runs.
			return;
		}
		for (let i = 0; i < pixels.data.length; i += 4) {
			const r = pixels.data[i];
			const g = pixels.data[i + 1];
			const b = pixels.data[i + 2];
			if (pixels.data[i + 3] < 128) {
				pixels.data[i + 3] = 0;
				continue;
			}
			const luma = (0.2126 * r + 0.7152 * g + 0.0722 * b) / 255;
			const colour = luma >= 0.5 ? hint : base;
			pixels.data[i] = colour[0];
			pixels.data[i + 1] = colour[1];
			pixels.data[i + 2] = colour[2];
			pixels.data[i + 3] = 255;
		}
		context.putImageData(pixels, x, 0);
	};

	const composeFallback = () => {
		if (disposed || fallbackStarted) return;
		fallbackStarted = true;
		count = Math.min(BACKDROP_FACE_FALLBACK_COUNT, BACKDROP_FACE_MAX_COUNT);
		uvRect = BACKDROP_FACE_FULL_UV;

		const canvas = makeCanvas();
		if (!canvas) return;
		canvas.width = count * BACKDROP_FACE_CELL_WIDTH;
		canvas.height = BACKDROP_FACE_CELL_HEIGHT;
		const context = canvas.getContext("2d");
		if (!context) return;

		for (let face = 0; face < count; face += 1) {
			const image = newImage();
			if (!image) break;
			image.onload = () => {
				if (disposed) return;
				const cellX = face * BACKDROP_FACE_CELL_WIDTH;
				context.drawImage(image, cellX, 0);
				quantizePalette(canvas, cellX, BACKDROP_FACE_CELL_WIDTH);
				fillCellSilhouette(canvas, cellX, BACKDROP_FACE_CELL_WIDTH, canvas.height);
				mask |= 1 << face;
				upload(canvas);
				onReady();
			};
			image.onerror = () => {
				// INFO: keep this face's bit clear; only that value falls back.
			};
			image.src = urls[face] ?? "";
			images.push(image);
		}
	};

	if (atlasUrl) {
		const atlas = newImage();
		if (atlas) {
			atlas.onload = () => {
				if (disposed) return;
				const cells = faceAtlasCellCount(atlas.width, atlas.height);
				// INFO: a zero-size decode is as unusable as a failed request.
				if (!cells) {
					composeFallback();
					return;
				}
				count = cells;
				uvRect = BACKDROP_FACE_FULL_UV;
				const cellWidth = atlas.width / cells;
				const processed = makeCanvas();
				if (processed) {
					processed.width = atlas.width;
					processed.height = atlas.height;
					const processedContext = processed.getContext("2d");
					if (processedContext) {
						processedContext.drawImage(atlas, 0, 0);
						for (let face = 0; face < count; face += 1) {
							const x = Math.round(face * cellWidth);
							const width = Math.round((face + 1) * cellWidth) - x;
							fillCellSilhouette(processed, x, width, atlas.height);
						}
						upload(processed);
					} else {
						upload(atlas);
					}
				} else {
					upload(atlas);
				}
				mask = (1 << count) - 1;
				onReady();
			};
			atlas.onerror = () => {
				if (!disposed) composeFallback();
			};
			atlas.src = atlasUrl;
			images.push(atlas);
		}
	} else {
		composeFallback();
	}

	return handle;
}
