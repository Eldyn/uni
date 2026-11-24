// jsdom has no 2D canvas, so the context is faked and the recorded blend ops
// are the evidence: a face tint must multiply the art (as the DOM sprites do),
// never replace its colours, or every card skin draws like the default deck.

import { describe, expect, it, vi } from "vitest";

const operations: string[] = [];

function fakeContext(canvas: HTMLCanvasElement) {
	const context = {
		canvas,
		fillStyle: "#000000",
		clearRect: () => {},
		drawImage: () => {},
		fillRect: () => {},
		putImageData: () => {},
		getImageData: () => ({ data: new Uint8ClampedArray(4) })
	} as unknown as CanvasRenderingContext2D & { globalCompositeOperation: string };
	let op = "source-over";
	Object.defineProperty(context, "globalCompositeOperation", {
		get: () => op,
		set: (value: string) => {
			op = value;
			operations.push(value);
		}
	});
	return context;
}

vi.spyOn(HTMLCanvasElement.prototype, "getContext").mockImplementation(function (
	this: HTMLCanvasElement,
	kind: string
) {
	return kind === "2d" ? fakeContext(this) : null;
} as HTMLCanvasElement["getContext"]);

const { getFaceTexture, preloadCardArt } = await import("$components/game/three/cardFaceAtlas");

const SKIN = "uni:card_face_midnight";

describe("card face tint", () => {
	it("multiplies a face skin's own art instead of replacing its colours", async () => {
		await preloadCardArt(SKIN, null);
		operations.length = 0;

		getFaceTexture({ type: "red", value: "5", turned: false, skinId: SKIN });

		expect(operations).toContain("multiply");
		expect(operations).toContain("destination-in");
		expect(operations).not.toContain("source-in");
	});

	it("still draws the default deck in the card colour", async () => {
		await preloadCardArt();
		operations.length = 0;

		getFaceTexture({ type: "red", value: "6", turned: false });

		expect(operations).toContain("source-in");
		expect(operations).not.toContain("multiply");
	});
});
