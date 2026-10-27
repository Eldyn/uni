import { describe, expect, it } from "vitest";
import { contentHashFromUrl } from "$components/game/three/assetTextures";

describe("contentHashFromUrl", () => {
	it("reads the content-hash prefix from a server asset URL", () => {
		const hash = "606a65e030fbe8b1";

		expect(contentHashFromUrl(`/assets/uni/sfx/sound/low/${hash}`)).toBe(hash);
		expect(contentHashFromUrl(`https://playuni.app/assets/uni/sfx/sound/low/${hash}`)).toBe(hash);
	});

	it("ignores a query or fragment and normalizes case", () => {
		expect(contentHashFromUrl("/assets/mod/a/b/c/0123456789ABCDEF?x=1")).toBe("0123456789abcdef");
		expect(contentHashFromUrl("/assets/mod/a/b/c/0123456789abcdef#frag")).toBe("0123456789abcdef");
	});

	it("returns null when the last segment is not a hash prefix", () => {
		expect(contentHashFromUrl("/assets/cards/base.png")).toBeNull();
		expect(contentHashFromUrl("/assets/mod/a/b/c/1234")).toBeNull();
		expect(contentHashFromUrl("")).toBeNull();
	});
});
