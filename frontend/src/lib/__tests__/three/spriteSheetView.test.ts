import { describe, expect, it } from "vitest";
import { Texture } from "three";
import { applyFrame, createSheetView } from "$components/game/three/spriteSheetView";
import { parseSpriteSheet } from "$components/game/entity/spriteSheet";

const sheet = parseSpriteSheet({ columns: 2, rows: 2 });
if (sheet === null) throw new Error("fixture must parse");

describe("sprite sheet views", () => {
	it("clones the texture and leaves the cached source untouched", () => {
		const source = new Texture();
		source.repeat.set(1, 1);
		const a = createSheetView(source);
		const b = createSheetView(source);
		applyFrame(a, sheet, 0);
		applyFrame(b, sheet, 3);
		expect(a).not.toBe(b);
		expect(source.offset.x).toBe(0);
		expect(source.repeat.x).toBe(1);
		expect(a.offset.x).toBe(0);
		expect(b.offset.x).toBe(0.5);
		expect(a.offset.y).toBe(0.5);
		expect(b.offset.y).toBe(0);
	});
});
