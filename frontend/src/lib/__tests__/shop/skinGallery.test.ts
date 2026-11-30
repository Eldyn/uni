import { describe, expect, it } from "vitest";
import type { ItemAsset } from "$lib/avatar/types";
import { CARD_VALUE_FACES } from "$lib/cards/skinFaces";
import {
	cardFaceScale,
	DEFAULT_CARD_FACE_ASSET,
	galleryColour,
	galleryFaces,
	galleryLabel,
	galleryRowStyle,
	initialGalleryFace,
	thumbScale
} from "$lib/shop/skinGallery";

const STILL_BOB: [number, number][] = [
	[0, 0],
	[0, 0],
	[0, 0],
	[0, 0],
	[0, 0]
];

function asset(path: string, faces?: Record<string, string>): ItemAsset {
	return { kind: "still", path, bob: STILL_BOB, ...(faces ? { faces } : {}) };
}

describe("skin gallery", () => {
	it("lists every value face of a skin with its own folder", () => {
		expect(galleryFaces(asset("cards/skins/midnight"))).toEqual([...CARD_VALUE_FACES]);
	});

	it("lists only the mapped value faces of a skin on the base folder, in order", () => {
		const faces = {
			jolly: "cards/skins/x/jolly.png",
			border: "cards/skins/x/border.png",
			skip: "cards/skins/x/skip.png",
			"3": "cards/skins/x/3.png"
		};
		expect(galleryFaces(asset("cards", faces))).toEqual(["3", "skip", "jolly"]);
	});

	it("lists every value face of the Default card face", () => {
		expect(galleryFaces(DEFAULT_CARD_FACE_ASSET)).toEqual([...CARD_VALUE_FACES]);
	});

	it("still shows the 7 for a skin that maps only layers", () => {
		expect(galleryFaces(asset("cards", { border: "cards/skins/x/border.png" }))).toEqual(["7"]);
	});

	it("opens on the 7 when defined, else on the first face", () => {
		expect(initialGalleryFace(["3", "7", "skip"])).toBe("7");
		expect(initialGalleryFace(["skip", "jolly"])).toBe("skip");
	});

	it("draws wilds white and cycles the suits over the other faces", () => {
		expect(galleryColour("0")).toBe("red");
		expect(galleryColour("1")).toBe("yellow");
		expect(galleryColour("7")).toBe("blue");
		expect(galleryColour("skip")).toBe("green");
		expect(galleryColour("jolly")).toBe("white");
		expect(galleryColour("jolly_draw4")).toBe("white");
		expect(galleryColour("bomb")).toBe("white");
	});

	it("labels numbers by their digit and the rest by a message", () => {
		expect(galleryLabel("7")).toEqual({ key: null, fallback: "7" });
		expect(galleryLabel("jolly").key).toBe("profile_card_jolly");
		expect(galleryLabel("bomb").key).toBe("profile_card_bomb");
		expect(galleryLabel("+2").fallback).toBe("+2");
	});

	it("fits the card at whole pixel scales", () => {
		expect(cardFaceScale(300, 300)).toBe(5);
		expect(cardFaceScale(100, 1000)).toBe(2);
		expect(cardFaceScale(10, 10)).toBe(1);
		expect(cardFaceScale(0, 0)).toBe(1);
	});

	it("lists the faces as chips on a short stage", () => {
		expect(galleryRowStyle(183)).toBe("chips");
		expect(galleryRowStyle(240)).toBe("cards");
	});

	it("doubles the thumbnails on a tall stage", () => {
		expect(thumbScale(300)).toBe(1);
		expect(thumbScale(420)).toBe(2);
	});
});
