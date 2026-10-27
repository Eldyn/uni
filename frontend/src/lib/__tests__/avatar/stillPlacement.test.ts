// A still part must land on the head of every shape. This test reads the
// bundled catalogue and its real PNGs, bakes each still part on each shape
// with the real compositor, and checks that no pixel is clipped by the frame
// and that the part sits on the shape's head.

import { afterAll, describe, expect, it } from "vitest";
import { PNG } from "pngjs";
import { setCatalogueForTest } from "$lib/avatar/catalogue";
import { parseCatalogue } from "$lib/avatar/catalogueSchema";
import { bakeLoadoutPixels } from "$lib/avatar/composite";
import type { PixelImage } from "$lib/avatar/pixels";
import { FRAME_COUNT, FRAME_SIZE, type Catalogue, type CatalogueItem } from "$lib/avatar/types";
import { avatarFixture } from "$lib/__tests__/avatar/avatarFixture";
// @ts-expect-error plain ESM helper without types
import { readMergedCatalogue } from "../../../../scripts/lib/avatarCatalogue.mjs";

// INFO: the art lives outside the Vite root, so it is read through Node
// built-ins (same pattern as catalogueFile.test.ts).
const nodeModule = (name: string) => import(/* @vite-ignore */ `node:${name}`);
const { readFileSync } = await nodeModule("fs");
const { dirname, join, resolve } = await nodeModule("path");
const { fileURLToPath } = await nodeModule("url");

const repoRoot = resolve(dirname(fileURLToPath(import.meta.url)), "../../../../..");
const assetRoot = join(repoRoot, "frontend/public/assets/avatar");
const catalogue: Catalogue = parseCatalogue(
	readMergedCatalogue(join(repoRoot, "avatar/catalogue"))
);

/** Rows below the top of the shape that count as its head. */
const HEAD_HEIGHT = 32;
/** Share of a part's pixels that must cover the head in every frame. */
const MIN_HEAD_COVER = 0.25;

const stills = catalogue.items.filter((item) => item.asset.kind === "still" && item.socket);
const shapes = catalogue.items.filter((item) => item.slot === "shape");

function readPng(path: string): PixelImage {
	const png = PNG.sync.read(readFileSync(join(assetRoot, path)));
	return { width: png.width, height: png.height, data: new Uint8ClampedArray(png.data) };
}

function opaqueAt(image: PixelImage, x: number, y: number): boolean {
	return image.data[(y * image.width + x) * 4 + 3] !== 0;
}

function bakeAlone(item: CatalogueItem, shapeId: string): PixelImage {
	return bakeLoadoutPixels([{ slot: item.slot, item, colours: [] }], shapeId, readPng);
}

/** The opaque pixels of the shape's head in one frame, as `x,y` keys. */
function headPixels(shapeStrip: PixelImage, frame: number): Set<string> {
	const head = new Set<string>();
	let top = -1;
	for (let y = 0; y < FRAME_SIZE; y++) {
		for (let x = 0; x < FRAME_SIZE; x++) {
			if (!opaqueAt(shapeStrip, frame * FRAME_SIZE + x, y)) continue;
			if (top < 0) top = y;
			if (y < top + HEAD_HEIGHT) head.add(`${x},${y}`);
		}
	}
	return head;
}

setCatalogueForTest(catalogue);
afterAll(() => setCatalogueForTest(avatarFixture()));

describe("still parts on the bundled catalogue", () => {
	it("covers the hats and the mask", () => {
		const ids = stills.map((item) => item.id);
		for (const id of ["uni:hat_crown", "uni:hat_cap", "uni:mask_bandit"]) {
			expect(ids).toContain(id);
		}
		expect(shapes.length).toBeGreaterThan(0);
	});

	for (const shape of shapes) {
		const shapeStrip = readPng(shape.asset.path);

		it.each(stills.map((item) => [item.id, item] as const))(
			`%s sits on the head of ${shape.id}`,
			(_id, item) => {
				const source = readPng(item.asset.path);
				let sourceOpaque = 0;
				for (let y = 0; y < source.height; y++) {
					for (let x = 0; x < source.width; x++) if (opaqueAt(source, x, y)) sourceOpaque += 1;
				}

				const strip = bakeAlone(item, shape.id);
				for (let frame = 0; frame < FRAME_COUNT; frame++) {
					const head = headPixels(shapeStrip, frame);
					let baked = 0;
					let onHead = 0;
					for (let y = 0; y < FRAME_SIZE; y++) {
						for (let x = 0; x < FRAME_SIZE; x++) {
							if (!opaqueAt(strip, frame * FRAME_SIZE + x, y)) continue;
							baked += 1;
							if (head.has(`${x},${y}`)) onHead += 1;
						}
					}
					expect(baked, `${item.id} frame ${frame} pixels clipped by the frame`).toBe(sourceOpaque);
					expect(
						onHead / baked,
						`${item.id} frame ${frame} share of pixels on the head`
					).toBeGreaterThanOrEqual(MIN_HEAD_COVER);
				}
			}
		);
	}
});
