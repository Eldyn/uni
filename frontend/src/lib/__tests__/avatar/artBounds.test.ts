import { describe, expect, it } from "vitest";
import { itemArtBounds } from "$lib/avatar/artBounds";
import { createImage, type PixelImage } from "$lib/avatar/pixels";
import { FRAME_SIZE, STRIP_WIDTH, type CatalogueItem } from "$lib/avatar/types";

const SOCKETS = {
	"uni:round": { eyes: [10, 20], mouth: [0, 0], head_top: [70, 4], body_center: [0, 0] }
} as const;

function paint(image: PixelImage, x: number, y: number): void {
	image.data[(y * image.width + x) * 4 + 3] = 255;
}

function still(socket?: "head_top"): CatalogueItem {
	return {
		id: "uni:hat_test",
		slot: "head_top",
		name: "Test",
		asset: {
			kind: "still",
			path: "x.png",
			bob: [
				[0, 0],
				[0, -1],
				[0, -2],
				[0, -1],
				[0, 0]
			]
		},
		regions: 0,
		rarity: "common",
		price: 1,
		...(socket ? { socket } : {})
	};
}

function strip(): CatalogueItem {
	return { ...still(), slot: "eyes", asset: { kind: "strip", path: "x.png" } };
}

const sockets = SOCKETS as unknown as Parameters<typeof itemArtBounds>[3];

describe("itemArtBounds", () => {
	it("places a still on its socket plus every bob frame", () => {
		const image = createImage(FRAME_SIZE, FRAME_SIZE);
		paint(image, 5, 10);
		paint(image, 8, 12);

		expect(itemArtBounds(image, still("head_top"), "uni:round", sockets)).toEqual({
			left: 75,
			top: 12,
			right: 79,
			bottom: 17
		});
	});

	it("clips art pushed past the frame edge", () => {
		const image = createImage(FRAME_SIZE, FRAME_SIZE);
		paint(image, 20, 10);
		paint(image, 40, 10);

		const bounds = itemArtBounds(image, still("head_top"), "uni:round", sockets);
		expect(bounds).toEqual({ left: 90, top: 12, right: 91, bottom: 15 });
	});

	it("unions the opaque pixels of every strip frame without a socket shift", () => {
		const image = createImage(STRIP_WIDTH, FRAME_SIZE);
		paint(image, 30, 40);
		paint(image, 4 * FRAME_SIZE + 50, 44);

		expect(itemArtBounds(image, strip(), "uni:round", sockets)).toEqual({
			left: 30,
			top: 40,
			right: 51,
			bottom: 45
		});
	});

	it("is null for art that draws nothing inside the frame", () => {
		const image = createImage(FRAME_SIZE, FRAME_SIZE);
		paint(image, 60, 10);

		expect(itemArtBounds(image, still("head_top"), "uni:round", sockets)).toBeNull();
		expect(
			itemArtBounds(createImage(FRAME_SIZE, FRAME_SIZE), still(), "uni:round", sockets)
		).toBeNull();
	});
});
