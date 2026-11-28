// The per-card state a shared card material reads from the geometry instead of
// from its own uniforms: tint and opacity in the `color` attribute alpha, the
// face atlas rects, the glint sweep, and the layer rect baked into `uv`.
//
// Attribute colours are not colour-managed by three: the shader reads them raw,
// so a `Color` written here must already hold working-space (linear) values.
// `new Color("#hex")` linearises at construction: write `color.r/g/b` as is and
// never convert again.
import { Color, Float32BufferAttribute, type BufferGeometry, type Vector4 } from "three";

const BASE_UV_KEY = "cardBaseUv";

export interface CardAttributeOptions {
	/** Face planes only: the two atlas rects the shader chooses between. */
	faceRect?: boolean;
	/** Planes that can glint: the sweep state per vertex. */
	glint?: boolean;
}

function vertexCount(geometry: BufferGeometry): number {
	const position = geometry.getAttribute("position");
	return position === undefined ? 0 : position.count;
}

function fillAttribute(geometry: BufferGeometry, name: string, itemSize: number, value: number) {
	const count = vertexCount(geometry);
	const array = new Float32Array(count * itemSize).fill(value);
	const existing = geometry.getAttribute(name);
	if (existing !== undefined && existing.itemSize === itemSize && existing.count === count) {
		(existing as Float32BufferAttribute).array.set(array);
		existing.needsUpdate = true;
		return existing as Float32BufferAttribute;
	}
	const attribute = new Float32BufferAttribute(array, itemSize);
	geometry.setAttribute(name, attribute);
	return attribute;
}

/** Creates the attributes a shared material reads, once per geometry. Values
 *  start white, a zero glint and the full face rect. */
export function ensureCardAttributes(
	geometry: BufferGeometry,
	options: CardAttributeOptions = {}
): void {
	const color = geometry.getAttribute("color");
	if (color === undefined || color.itemSize !== 4) {
		fillAttribute(geometry, "color", 4, 1);
	}
	if (options.glint === true && geometry.getAttribute("aGlint") === undefined) {
		fillAttribute(geometry, "aGlint", 2, 0);
	}
	if (options.faceRect === true) {
		if (geometry.getAttribute("aUvRectFront") === undefined) {
			const rect = fillAttribute(geometry, "aUvRectFront", 4, 1);
			writeRect(rect, 0, 0, 1, 1);
		}
		if (geometry.getAttribute("aUvRectBack") === undefined) {
			const rect = fillAttribute(geometry, "aUvRectBack", 4, 1);
			writeRect(rect, 0, 0, 1, 1);
		}
	}
}

function writeRect(
	attribute: Float32BufferAttribute,
	x: number,
	y: number,
	z: number,
	w: number
): void {
	const array = attribute.array as Float32Array;
	// Vertex 0 is enough: this writes the same value to every vertex, so an
	// equal vertex 0 means the whole buffer already holds it. The compare is
	// against what the buffer can store (`Math.fround`), or a value like 0.4
	// would never match its own float32 image.
	if (
		array[0] === Math.fround(x) &&
		array[1] === Math.fround(y) &&
		array[2] === Math.fround(z) &&
		array[3] === Math.fround(w)
	)
		return;
	for (let vertex = 0; vertex < attribute.count; vertex += 1) {
		array[vertex * 4] = x;
		array[vertex * 4 + 1] = y;
		array[vertex * 4 + 2] = z;
		array[vertex * 4 + 3] = w;
	}
	attribute.needsUpdate = true;
}

/** Writes one tint and opacity onto every vertex. `color` must hold linear
 *  values: `new Color("#hex")` already does. An unchanged value uploads
 *  nothing, so a caller may re-run with the same numbers for free. */
export function writeVertexColor(geometry: BufferGeometry, color: Color, opacity: number): void {
	const attribute = geometry.getAttribute("color") as Float32BufferAttribute | undefined;
	if (attribute === undefined) return;
	const array = attribute.array as Float32Array;
	if (
		array[0] === Math.fround(color.r) &&
		array[1] === Math.fround(color.g) &&
		array[2] === Math.fround(color.b) &&
		array[3] === Math.fround(opacity)
	)
		return;
	for (let vertex = 0; vertex < attribute.count; vertex += 1) {
		array[vertex * 4] = color.r;
		array[vertex * 4 + 1] = color.g;
		array[vertex * 4 + 2] = color.b;
		array[vertex * 4 + 3] = opacity;
	}
	attribute.needsUpdate = true;
}

/** Writes the atlas rect the front and back of a face plane sample. */
export function writeFaceRects(geometry: BufferGeometry, front: Vector4, back: Vector4): void {
	const frontAttribute = geometry.getAttribute("aUvRectFront") as
		Float32BufferAttribute | undefined;
	const backAttribute = geometry.getAttribute("aUvRectBack") as Float32BufferAttribute | undefined;
	if (frontAttribute === undefined || backAttribute === undefined) return;
	writeRect(frontAttribute, front.x, front.y, front.z, front.w);
	writeRect(backAttribute, back.x, back.y, back.z, back.w);
}

/** Writes the glint sweep phase and strength. */
export function writeGlint(geometry: BufferGeometry, phase: number, strength: number): void {
	const attribute = geometry.getAttribute("aGlint") as Float32BufferAttribute | undefined;
	if (attribute === undefined) return;
	const array = attribute.array as Float32Array;
	if (array[0] === Math.fround(strength) && array[1] === Math.fround(phase)) return;
	for (let vertex = 0; vertex < attribute.count; vertex += 1) {
		array[vertex * 2] = strength;
		array[vertex * 2 + 1] = phase;
	}
	attribute.needsUpdate = true;
}

/** Bakes a layer's atlas rect into the plane uv. The first call remembers the
 *  plane's own 0..1 uv, so a later rect maps from the same corners. */
export function writeLayerRect(geometry: BufferGeometry, rect: Vector4): void {
	const uv = geometry.getAttribute("uv") as Float32BufferAttribute | undefined;
	if (uv === undefined) return;
	const stored = geometry.userData[BASE_UV_KEY] as Float32Array | undefined;
	const base = stored ?? Float32Array.from(uv.array as Float32Array);
	if (stored === undefined) geometry.userData[BASE_UV_KEY] = base;
	const array = uv.array as Float32Array;
	for (let vertex = 0; vertex < uv.count; vertex += 1) {
		array[vertex * 2] = rect.x + base[vertex * 2] * rect.z;
		array[vertex * 2 + 1] = rect.y + base[vertex * 2 + 1] * rect.w;
	}
	uv.needsUpdate = true;
}
