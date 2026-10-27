// The isolated stage must frame where an item's art really lands. This test
// reads the bundled catalogue and its real PNGs, bakes each avatar part alone
// with the real compositor, and checks that every opaque pixel of every frame
// sits inside the isolated viewport.

import { afterAll, describe, expect, it } from "vitest";
// @ts-expect-error pngjs ships no types
import { PNG } from "pngjs";
import { itemArtBounds } from "$lib/avatar/artBounds";
import { setCatalogueForTest } from "$lib/avatar/catalogue";
import { parseCatalogue } from "$lib/avatar/catalogueSchema";
import { bakeLoadoutPixels } from "$lib/avatar/composite";
import type { PixelImage } from "$lib/avatar/pixels";
import { FRAME_COUNT, FRAME_SIZE, type AvatarSlot, type Catalogue } from "$lib/avatar/types";
import { isolatedViewport } from "$lib/shop/itemView";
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

const PART_SLOTS: AvatarSlot[] = ["eyes", "mouth", "head_top", "mask", "bodywear", "motif"];
const parts = catalogue.items.filter((item) => PART_SLOTS.includes(item.slot));
const shapes = Object.keys(catalogue.shape_sockets);

function readPng(path: string): PixelImage {
	const png = PNG.sync.read(readFileSync(join(assetRoot, path)));
	return { width: png.width, height: png.height, data: new Uint8ClampedArray(png.data) };
}

setCatalogueForTest(catalogue);
afterAll(() => setCatalogueForTest(avatarFixture()));

describe("isolated viewport on the bundled catalogue", () => {
	it("covers every avatar part slot, including the cases that broke", () => {
		const ids = parts.map((item) => item.id);
		for (const id of ["uni:hat_crown", "uni:hat_cap", "uni:mask_bandit", "uni:eyes_wide"]) {
			expect(ids).toContain(id);
		}
		expect(ids).toContain("uni:eyes_dot");
		expect(new Set(parts.map((item) => item.slot))).toEqual(new Set(PART_SLOTS));
	});

	for (const shapeId of shapes) {
		it.each(parts.map((item) => [item.id, item] as const))(
			`frames all of %s on ${shapeId}`,
			(_id, item) => {
				const image = readPng(item.asset.path);
				const bounds = itemArtBounds(image, item, shapeId, catalogue.shape_sockets);
				expect(bounds, `${item.id} draws inside the frame`).not.toBeNull();

				const viewport = isolatedViewport(item, bounds);
				const half = viewport.span / 2;
				const view = {
					left: viewport.centerX - half,
					top: viewport.centerY - half,
					right: viewport.centerX + half,
					bottom: viewport.centerY + half
				};
				expect(view.left).toBeGreaterThanOrEqual(0);
				expect(view.top).toBeGreaterThanOrEqual(0);
				expect(view.right).toBeLessThanOrEqual(FRAME_SIZE);
				expect(view.bottom).toBeLessThanOrEqual(FRAME_SIZE);

				const strip = bakeLoadoutPixels([{ slot: item.slot, item, colours: [] }], shapeId, (path) =>
					readPng(path)
				);
				let opaque = 0;
				const outside: string[] = [];
				for (let frame = 0; frame < FRAME_COUNT; frame++) {
					for (let y = 0; y < FRAME_SIZE; y++) {
						for (let x = 0; x < FRAME_SIZE; x++) {
							const alpha = strip.data[(y * strip.width + frame * FRAME_SIZE + x) * 4 + 3];
							if (alpha === 0) continue;
							opaque += 1;
							const inside = x >= view.left && x < view.right && y >= view.top && y < view.bottom;
							if (!inside && outside.length < 5) outside.push(`f${frame} ${x},${y}`);
						}
					}
				}
				expect(opaque, `${item.id} bakes visible pixels`).toBeGreaterThan(0);
				expect(outside, `${item.id} pixels outside the viewport`).toEqual([]);
			}
		);
	}
});
