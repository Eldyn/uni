import { describe, it, expect } from "vitest";
import { BufferGeometry, Color, Float32BufferAttribute, PlaneGeometry, Vector4 } from "three";
import {
	ensureCardAttributes,
	writeFaceRects,
	writeGlint,
	writeLayerRect,
	writeVertexColor
} from "$components/game/three/cardPlaneAttributes";

function plane(): PlaneGeometry {
	return new PlaneGeometry(1, 1);
}

function attribute(geometry: BufferGeometry, name: string): Float32BufferAttribute {
	return geometry.getAttribute(name) as Float32BufferAttribute;
}

describe("cardPlaneAttributes: the buffers a shared card material reads", () => {
	it("creates a four-component colour and a zero glint by default", () => {
		const geometry = new PlaneGeometry(1, 1);
		ensureCardAttributes(geometry, { glint: true });

		expect(geometry.getAttribute("color").itemSize).toBe(4);
		expect([...attribute(geometry, "color").array]).toEqual(new Array(16).fill(1));
		expect(geometry.getAttribute("aGlint").itemSize).toBe(2);
		expect([...attribute(geometry, "aGlint").array]).toEqual(new Array(8).fill(0));
		expect(geometry.getAttribute("aUvRectFront")).toBeUndefined();
	});

	it("creates the face rects only for a face plane", () => {
		const geometry = plane();
		ensureCardAttributes(geometry, { faceRect: true });
		expect(geometry.getAttribute("aUvRectFront").itemSize).toBe(4);
		expect(geometry.getAttribute("aUvRectBack").itemSize).toBe(4);
		expect([...attribute(geometry, "aUvRectFront").array]).toEqual([
			0, 0, 1, 1, 0, 0, 1, 1, 0, 0, 1, 1, 0, 0, 1, 1
		]);
	});

	it("writes the colour and the alpha to all four vertices", () => {
		const geometry = plane();
		ensureCardAttributes(geometry);
		const color = attribute(geometry, "color");
		const before = color.version;

		writeVertexColor(geometry, new Color(1, 0, 0), 0.25);

		const values = [...color.array];
		for (let vertex = 0; vertex < 4; vertex += 1) {
			expect(values.slice(vertex * 4, vertex * 4 + 4)).toEqual([1, 0, 0, 0.25]);
		}
		expect(color.version).toBeGreaterThan(before);
	});

	it("stores linear values, not the sRGB ones", () => {
		const geometry = plane();
		ensureCardAttributes(geometry);

		writeVertexColor(geometry, new Color("#808080"), 1);

		const values = [...attribute(geometry, "color").array];
		// sRGB 0x80 is ~0.216 once linear, and the attribute is read raw.
		expect(values[0]).toBeCloseTo(0.2158, 3);
		expect(values[0]).not.toBeCloseTo(0x80 / 255, 2);
	});

	it("ensures once and keeps the written values", () => {
		const geometry = plane();
		ensureCardAttributes(geometry);
		writeVertexColor(geometry, new Color(0, 1, 0), 0.5);
		const color = attribute(geometry, "color");
		const values = [...color.array];

		ensureCardAttributes(geometry);

		expect(attribute(geometry, "color")).toBe(color);
		expect([...color.array]).toEqual(values);
	});

	it("gives each geometry its own buffers", () => {
		const first = plane();
		const second = plane();
		ensureCardAttributes(first);
		ensureCardAttributes(second);

		writeVertexColor(first, new Color(1, 0, 0), 1);
		writeVertexColor(second, new Color(0, 0, 1), 1);

		expect(attribute(first, "color")).not.toBe(attribute(second, "color"));
		expect(attribute(first, "color").array[0]).toBe(1);
		expect(attribute(second, "color").array[0]).toBe(0);
	});

	it("writes the front and back face rects into the vertex attributes", () => {
		const geometry = plane();
		ensureCardAttributes(geometry, { faceRect: true });
		const frontEntry = { u0: 0.25, v0: 0.5, u1: 0.5, v1: 0.75 };
		const backEntry = { u0: 0, v0: 0, u1: 0.25, v1: 0.5 };
		const toRect = (entry: typeof frontEntry) =>
			new Vector4(entry.u0, entry.v0, entry.u1 - entry.u0, entry.v1 - entry.v0);

		writeFaceRects(geometry, toRect(frontEntry), toRect(backEntry));

		const front = attribute(geometry, "aUvRectFront");
		const back = attribute(geometry, "aUvRectBack");
		expect([...front.array].slice(0, 4)).toEqual([0.25, 0.5, 0.25, 0.25]);
		expect([...back.array].slice(0, 4)).toEqual([0, 0, 0.25, 0.5]);
		for (let vertex = 1; vertex < 4; vertex += 1) {
			expect([...front.array].slice(vertex * 4, vertex * 4 + 4)).toEqual([0.25, 0.5, 0.25, 0.25]);
		}
		for (const entry of [frontEntry, backEntry]) {
			expect(entry.u0 + (entry.u1 - entry.u0)).toBeCloseTo(entry.u1);
			expect(entry.v0 + (entry.v1 - entry.v0)).toBeCloseTo(entry.v1);
		}
	});

	it("writes the glint strength and phase into one vec2 per vertex", () => {
		const geometry = plane();
		ensureCardAttributes(geometry, { glint: true });
		const glint = attribute(geometry, "aGlint");
		const before = glint.version;

		writeGlint(geometry, 0.375, 1);

		expect([...glint.array].slice(0, 2)).toEqual([1, 0.375]);
		expect(glint.version).toBeGreaterThan(before);
	});

	it("writes nothing when the value it is given did not change", () => {
		const geometry = plane();
		ensureCardAttributes(geometry, { faceRect: true, glint: true });
		const color = attribute(geometry, "color");
		const front = attribute(geometry, "aUvRectFront");
		const glint = attribute(geometry, "aGlint");
		const rect = new Vector4(0.25, 0.5, 0.25, 0.25);
		const tint = new Color(0.5, 0.25, 0.125);

		writeVertexColor(geometry, tint, 0.4);
		writeFaceRects(geometry, rect, rect);
		writeGlint(geometry, 0.25, 1);
		const versions = [color.version, front.version, glint.version];

		// The same numbers again: a dim fade that re-runs on an unchanged colour,
		// or a face plan rebuilt from the same entry, must upload nothing.
		writeVertexColor(geometry, tint, 0.4);
		writeFaceRects(geometry, rect, rect);
		writeGlint(geometry, 0.25, 1);

		expect([color.version, front.version, glint.version]).toEqual(versions);

		// A real change still takes the upload.
		writeVertexColor(geometry, tint, 0.5);
		writeFaceRects(geometry, new Vector4(0, 0, 1, 1), rect);
		writeGlint(geometry, 0.5, 1);

		expect([color.version, front.version, glint.version]).not.toEqual(versions);
	});

	it("bakes the layer rect into the plane uv, idempotently", () => {
		const geometry = plane();
		ensureCardAttributes(geometry);
		const rect = new Vector4(0.5, 0.25, 0.25, 0.5);

		writeLayerRect(geometry, rect);

		const uv = attribute(geometry, "uv");
		expect([...uv.array]).toEqual([0.5, 0.75, 0.75, 0.75, 0.5, 0.25, 0.75, 0.25]);

		writeLayerRect(geometry, rect);

		expect([...uv.array]).toEqual([0.5, 0.75, 0.75, 0.75, 0.5, 0.25, 0.75, 0.25]);
	});
});
