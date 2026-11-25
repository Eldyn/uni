// The shop preview bob must stay off the paint path too: the sheet is one
// element wide, it moves by a compositor translate, and a clipped box shows
// one frame. A jsdom run cannot count repaints, so this pins the properties
// that decide it. The stage panel keeps its own dotted background position.
import { describe, it, expect } from "vitest";
import stageSource from "$components/shop/ItemStage.svelte?raw";
import { FRAME_COUNT } from "$lib/avatar/types";

const keyframesStart = stageSource.indexOf("@keyframes stage-bob");
const keyframesHeader = stageSource.indexOf("{", keyframesStart);

/** The body of the `@keyframes stage-bob` block, up to its own closing brace. */
function keyframesBlock(): string {
	let depth = 0;
	for (let index = keyframesHeader; index < stageSource.length; index += 1) {
		if (stageSource[index] === "{") depth += 1;
		else if (stageSource[index] === "}") {
			depth -= 1;
			if (depth === 0) return stageSource.slice(keyframesStart, index + 1);
		}
	}
	return "";
}

const keyframes = keyframesBlock();

/** The body of the first rule that starts with `selector`. */
function ruleBody(source: string, selector: string): string {
	const start = source.indexOf(selector);
	const open = source.indexOf("{", start);
	const close = source.indexOf("}", open);
	return source.slice(open + 1, close);
}

describe("shop stage bob paint cost", () => {
	it("walks the sheet with translate, not background-position", () => {
		expect(keyframes).toMatch(/translate:\s*0 0;/);
		expect(keyframes).toMatch(/translate:\s*-100% 0;/);
		expect(keyframes.slice(keyframes.indexOf("{"))).not.toMatch(/background/);
	});

	it("animates no property that triggers layout or paint", () => {
		const body = keyframes.slice(keyframes.indexOf("{"));
		expect(body).not.toMatch(/width|height|top|left|margin|padding/);
	});

	it("clips one frame of a box that keeps its size", () => {
		const box = ruleBody(stageSource, ".stage-sprite {");
		expect(box).toMatch(/overflow:\s*hidden/);
		expect(box).toMatch(/contain:\s*paint/);
		const strip = ruleBody(stageSource, ".stage-sprite-strip {");
		expect(strip).toMatch(/width:\s*calc\(var\(--strip-frames\) \* 100%\)/);
		expect(strip).toMatch(/will-change:\s*transform/);
		expect(strip).not.toMatch(/background-position/);
		expect(stageSource).toContain("--strip-frames: {FRAME_COUNT}");
		expect(stageSource).toMatch(/steps\(\{FRAME_COUNT\}\)/);
		expect(FRAME_COUNT).toBe(5);
	});

	it("stops the walk under reduced motion", () => {
		const reduced =
			stageSource.match(/@media \(prefers-reduced-motion: reduce\)\s*\{([^}]*)\}/)?.[1] ?? "";
		expect(reduced).toContain(".stage-sprite-strip");
	});
});
