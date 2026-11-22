import { describe, expect, it } from "vitest";
import {
	DEFAULT_SHEET_FPS,
	frameCell,
	frameIndexAt,
	frameUv,
	parseSpriteSheet,
	sheetClip
} from "$components/game/entity/spriteSheet";

describe("parseSpriteSheet", () => {
	it("accepts a minimal grid and builds the implicit clip", () => {
		const sheet = parseSpriteSheet({ columns: 4, rows: 1 });
		expect(sheet).not.toBeNull();
		expect(sheet?.count).toBe(4);
		expect(sheet?.fps).toBe(DEFAULT_SHEET_FPS);
		expect(sheet?.loop).toBe(true);
		expect(sheet?.clips).toEqual([
			{ name: "default", from: 0, to: 3, fps: DEFAULT_SHEET_FPS, loop: true }
		]);
	});

	it("defaults count to columns * rows and clamps it", () => {
		expect(parseSpriteSheet({ columns: 4, rows: 2 })?.count).toBe(8);
		expect(parseSpriteSheet({ columns: 4, rows: 2, count: 99 })?.count).toBe(8);
		expect(parseSpriteSheet({ columns: 4, rows: 2, count: 0 })?.count).toBe(1);
	});

	it("rejects a missing or out-of-range grid", () => {
		expect(parseSpriteSheet(undefined)).toBeNull();
		expect(parseSpriteSheet({ columns: 0, rows: 1 })).toBeNull();
		expect(parseSpriteSheet({ columns: 65, rows: 1 })).toBeNull();
		expect(parseSpriteSheet({ columns: 1.5, rows: 1 })).toBeNull();
	});

	it("clamps fps and reads loop", () => {
		expect(parseSpriteSheet({ columns: 1, rows: 1, fps: 120 })?.fps).toBe(60);
		expect(parseSpriteSheet({ columns: 1, rows: 1, fps: -1 })?.fps).toBe(DEFAULT_SHEET_FPS);
		expect(parseSpriteSheet({ columns: 1, rows: 1, loop: false })?.loop).toBe(false);
	});

	it("converts row clips to absolute frame ranges", () => {
		const sheet = parseSpriteSheet({
			columns: 4,
			rows: 2,
			clips: {
				idle: { row: 0, from: 0, to: 1 },
				hit: { row: 1, from: 1, to: 2, fps: 20, loop: false }
			}
		});
		expect(sheet?.clips).toEqual([
			{ name: "idle", from: 0, to: 1, fps: DEFAULT_SHEET_FPS, loop: true },
			{ name: "hit", from: 5, to: 6, fps: 20, loop: false }
		]);
	});

	it("drops a clip that leaves its row or the used frame count", () => {
		const sheet = parseSpriteSheet({
			columns: 4,
			rows: 2,
			count: 6,
			clips: {
				ok: { row: 1, from: 0, to: 1 },
				over: { row: 1, from: 0, to: 3 },
				backwards: { from: 3, to: 1 }
			}
		});
		expect(sheet?.clips.map((clip) => clip.name)).toEqual(["ok"]);
	});

	it("keeps at most sixteen clips and drops bad names", () => {
		const clips: Record<string, unknown> = {
			"": { from: 0, to: 0 },
			["x".repeat(65)]: { from: 0, to: 0 }
		};
		for (let i = 0; i < 20; i++) clips[`clip_${i}`] = { from: 0, to: 0 };
		const parsed = parseSpriteSheet({ columns: 1, rows: 1, clips });
		expect(parsed?.clips).toHaveLength(16);
		expect(parsed?.clips.every((clip) => clip.name.startsWith("clip_"))).toBe(true);
	});
});

describe("sheetClip", () => {
	const sheet = parseSpriteSheet({
		columns: 2,
		rows: 1,
		clips: { idle: { from: 0, to: 0 }, hit: { from: 1, to: 1 } }
	});
	if (sheet === null) throw new Error("fixture must parse");

	it("resolves a name and falls back to the first clip", () => {
		expect(sheetClip(sheet, "hit")?.from).toBe(1);
		expect(sheetClip(sheet, undefined)?.name).toBe("idle");
	});

	it("returns null for an unknown name", () => {
		expect(sheetClip(sheet, "missing")).toBeNull();
	});
});

describe("frame timing and UVs", () => {
	const sheet = parseSpriteSheet({ columns: 4, rows: 2, fps: 10 });
	if (sheet === null) throw new Error("fixture must parse");
	const clip = sheet.clips[0];

	it("advances frames with fps", () => {
		expect(frameIndexAt(clip, 0)).toBe(0);
		expect(frameIndexAt(clip, 0.19)).toBe(1);
		expect(frameIndexAt(clip, 0.2)).toBe(2);
	});

	it("wraps a loop and clamps a one-shot", () => {
		const loop = parseSpriteSheet({ columns: 3, rows: 1, fps: 10 });
		const once = parseSpriteSheet({ columns: 3, rows: 1, fps: 10, loop: false });
		if (loop === null || once === null) throw new Error("fixture must parse");
		expect(frameIndexAt(loop.clips[0], 0.35)).toBe(0);
		expect(frameIndexAt(once.clips[0], 0.35)).toBe(2);
		expect(frameIndexAt(once.clips[0], 99)).toBe(2);
	});

	it("maps an absolute frame to a cell and a UV rect", () => {
		expect(frameCell(sheet, 5)).toEqual({ row: 1, column: 1 });
		expect(frameUv(sheet, 0)).toEqual({
			offsetX: 0,
			offsetY: 0.5,
			repeatX: 0.25,
			repeatY: 0.5
		});
		expect(frameUv(sheet, 5)).toEqual({
			offsetX: 0.25,
			offsetY: 0,
			repeatX: 0.25,
			repeatY: 0.5
		});
	});
});
