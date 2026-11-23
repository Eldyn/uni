/**
 * @file cardFaceAtlas.ts
 * @brief The face texture for the Shop backdrop: the committed ten-value
 * atlas, or a runtime composition of the base deck art if that atlas fails.
 * The shader maps luminance and alpha onto the two home colours, so missing
 * faces fall back to a procedural face and a failed atlas never fails the
 * backdrop.
 */

/** Faces in one row. Must match the shader's FACE_COUNT. */
export const BACKDROP_FACE_COUNT = 10;

/**
 * Primary atlas: ten 86x120 grayscale+alpha cells in one row, values 0..9
 * left to right. Repaint this file to change the backdrop faces; keep the
 * 10x1 grid, the 86x120 cell, the 43:60 aspect and grayscale+alpha only.
 */
export const BACKDROP_FACE_ATLAS = "/assets/cards/backdrop/faces.png";
export const BACKDROP_FACE_ATLAS_CELL_WIDTH = 86;
export const BACKDROP_FACE_ATLAS_CELL_HEIGHT = 120;

/**
 * Fallback face art, used only when the atlas fails to load or has zero
 * size: one file per value, composed into the same row at runtime.
 */
export const BACKDROP_FACE_URLS: readonly string[] = Array.from(
	{ length: BACKDROP_FACE_COUNT },
	(_, face) => `/assets/cards/${face}.png`
);
export const BACKDROP_FACE_CELL_WIDTH = 43;
export const BACKDROP_FACE_CELL_HEIGHT = 60;

export interface CardFaceAtlas {
	readonly texture: WebGLTexture | null;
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
 * The committed atlas is loaded first. If it errors or reports a zero size,
 * the ten base-deck files are composed into a row instead; a single broken
 * fallback file only clears that face's bit, so only cards showing that value
 * use the procedural face.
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

	const composeFallback = () => {
		if (disposed || fallbackStarted) return;
		fallbackStarted = true;

		const canvas = makeCanvas();
		if (!canvas) return;
		canvas.width = BACKDROP_FACE_COUNT * BACKDROP_FACE_CELL_WIDTH;
		canvas.height = BACKDROP_FACE_CELL_HEIGHT;
		const context = canvas.getContext("2d");
		if (!context) return;

		for (let face = 0; face < BACKDROP_FACE_COUNT; face += 1) {
			const image = newImage();
			if (!image) break;
			image.onload = () => {
				if (disposed) return;
				context.drawImage(image, face * BACKDROP_FACE_CELL_WIDTH, 0);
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
				// INFO: a zero-size decode is as unusable as a failed request.
				if (!atlas.width || !atlas.height) {
					composeFallback();
					return;
				}
				upload(atlas);
				mask = (1 << BACKDROP_FACE_COUNT) - 1;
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
