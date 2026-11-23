/**
 * @file cardBackTexture.ts
 * @brief The one texture the Shop backdrop samples: the normal card back,
 * mapped to the two home colours by the shader. A failed load leaves the
 * shader's procedural back in place, so the backdrop never fails.
 */

/**
 * The committed card back: 86x120, grayscale+alpha, the normal back motif.
 * Repaint this file (or point this at another grayscale/alpha PNG) to change
 * the backdrop back; the game's own back.png stays untouched.
 */
export const BACKDROP_CARD_BACK_URL = "/assets/cards/backdrop/back.png";

export interface CardBackTexture {
	readonly texture: WebGLTexture | null;
	/** False until the image uploads; the shader then draws its procedural back. */
	readonly ready: boolean;
	dispose(): void;
}

/**
 * Creates a NEAREST-filtered texture and fills it from `url` when the image
 * arrives. A 1x1 transparent texel is uploaded first so the sampler is always
 * complete. The shader maps luminance and alpha onto the two palette
 * colours, so a grayscale or alpha-only mask works as a drop-in replacement.
 */
export function loadCardBackTexture(
	gl: WebGL2RenderingContext,
	onReady: () => void,
	url: string = BACKDROP_CARD_BACK_URL,
	unit = 0
): CardBackTexture {
	const texture = gl.createTexture();
	let ready = false;
	let disposed = false;

	gl.activeTexture(gl.TEXTURE0 + unit);
	gl.bindTexture(gl.TEXTURE_2D, texture);
	gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, gl.NEAREST);
	gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MAG_FILTER, gl.NEAREST);
	gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_S, gl.CLAMP_TO_EDGE);
	gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_T, gl.CLAMP_TO_EDGE);
	gl.texImage2D(gl.TEXTURE_2D, 0, gl.RGBA, 1, 1, 0, gl.RGBA, gl.UNSIGNED_BYTE, new Uint8Array(4));

	const image = typeof Image === "undefined" ? null : new Image();
	if (image) {
		image.decoding = "async";
		image.onload = () => {
			if (disposed || !texture) return;
			// INFO: a zero-size decode is as unusable as a failed request.
			if (!image.width || !image.height) return;
			gl.activeTexture(gl.TEXTURE0 + unit);
			gl.bindTexture(gl.TEXTURE_2D, texture);
			gl.texImage2D(gl.TEXTURE_2D, 0, gl.RGBA, gl.RGBA, gl.UNSIGNED_BYTE, image);
			ready = true;
			onReady();
		};
		image.onerror = () => {
			// INFO: the shader reads `ready` as 0 and draws its procedural back.
		};
		image.src = url;
	}

	return {
		get texture() {
			return texture;
		},
		get ready() {
			return ready;
		},
		dispose() {
			disposed = true;
			if (image) {
				image.onload = null;
				image.onerror = null;
			}
			if (texture) gl.deleteTexture(texture);
		}
	};
}
