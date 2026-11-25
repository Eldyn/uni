import { afterAll, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import { CanvasTexture, NearestFilter, SRGBColorSpace } from "three";
import { createImage, type PixelImage } from "$lib/avatar/pixels";
import { FRAME_COUNT, FRAME_SIZE, STRIP_WIDTH, type Loadout } from "$lib/avatar/types";

type BrowserModule = typeof import("$lib/avatar/browser");

vi.mock("$lib/avatar/browser", async (importOriginal) => {
	const actual = await importOriginal<BrowserModule>();
	return { ...actual, decodePng: vi.fn() };
});

vi.mock("$lib/avatar/bakeCache", () => ({ getBakeCache: vi.fn() }));

import { getBakeCache } from "$lib/avatar/bakeCache";
import * as browser from "$lib/avatar/browser";
import { decodePng } from "$lib/avatar/browser";
import { defaultLoadout } from "$lib/avatar/defaultLoadout";
import {
	BOT_STRIP_PATH,
	SHARED_STRIP_LIMIT,
	avatarTextureKey,
	createAvatarTexture,
	loadAvatarTexture,
	resetAvatarTextureCache
} from "$components/game/three/avatarTexture";

const stripe: PixelImage = createImage(STRIP_WIDTH, FRAME_SIZE);

const humanLoadout: Loadout = { shape: "uni:round", skin: "basic:red", slots: {} };

/** jsdom has no 2D context; a no-op one is enough to build a CanvasTexture. */
beforeAll(() => {
	const fakeGetContext = function (this: HTMLCanvasElement) {
		return { canvas: this, putImageData: () => {} } as unknown as CanvasRenderingContext2D;
	} as unknown as HTMLCanvasElement["getContext"];
	vi.spyOn(HTMLCanvasElement.prototype, "getContext").mockImplementation(fakeGetContext);

	if (typeof globalThis.ImageData === "undefined") {
		vi.stubGlobal(
			"ImageData",
			class {
				data: Uint8ClampedArray;
				width: number;
				height: number;
				constructor(data: Uint8ClampedArray, width: number, height: number) {
					this.data = data;
					this.width = width;
					this.height = height;
				}
			}
		);
	}
});

afterAll(() => {
	vi.restoreAllMocks();
	vi.unstubAllGlobals();
});

beforeEach(() => {
	vi.clearAllMocks();
	resetAvatarTextureCache();
});

describe("createAvatarTexture", () => {
	it("sets sRGB colour space, nearest filter and repeat 1/5", () => {
		const texture = createAvatarTexture(stripe);

		expect(texture).toBeInstanceOf(CanvasTexture);
		expect(texture.colorSpace).toBe(SRGBColorSpace);
		expect(texture.magFilter).toBe(NearestFilter);
		expect(texture.minFilter).toBe(NearestFilter);
		expect(texture.repeat.x).toBeCloseTo(1 / FRAME_COUNT);
		expect(texture.repeat.y).toBe(1);
		expect(texture.offset.x).toBe(0);
	});
});

describe("avatarTextureKey", () => {
	it("is equal for equal loadouts in different objects and changes with the look", () => {
		const copy: Loadout = structuredClone(humanLoadout);
		const recoloured: Loadout = { ...humanLoadout, skin: "basic:blue" };

		expect(avatarTextureKey(copy, false)).toBe(avatarTextureKey(humanLoadout, false));
		expect(avatarTextureKey(recoloured, false)).not.toBe(avatarTextureKey(humanLoadout, false));
		expect(avatarTextureKey(humanLoadout, true)).toBe(avatarTextureKey(null, true));
	});
});

describe("loadAvatarTexture", () => {
	it("loads the bot strip and never bakes for a bot", async () => {
		const get = vi.fn();
		vi.mocked(getBakeCache).mockReturnValue({ get } as never);
		vi.mocked(decodePng).mockResolvedValue(stripe);

		const texture = await loadAvatarTexture(humanLoadout, true);

		expect(decodePng).toHaveBeenCalledWith(BOT_STRIP_PATH);
		expect(get).not.toHaveBeenCalled();
		expect(texture).toBeInstanceOf(CanvasTexture);

		// Later bot seats reuse the decoded sheet instead of fetching it again.
		await Promise.all([loadAvatarTexture(null, true), loadAvatarTexture(null, true)]);
		expect(decodePng).toHaveBeenCalledTimes(1);
	});

	it("bakes a human loadout through the cache", async () => {
		const get = vi.fn().mockResolvedValue({ hash: "h", image: stripe });
		vi.mocked(getBakeCache).mockReturnValue({ get } as never);

		const texture = await loadAvatarTexture(humanLoadout, false);

		expect(get).toHaveBeenCalledTimes(1);
		expect(get).toHaveBeenCalledWith(humanLoadout);
		expect(texture).toBeInstanceOf(CanvasTexture);
	});

	it("bakes the default look when the loadout is missing", async () => {
		const get = vi.fn().mockResolvedValue({ hash: "d", image: stripe });
		vi.mocked(getBakeCache).mockReturnValue({ get } as never);

		await loadAvatarTexture(null, false);

		expect(get).toHaveBeenCalledWith(defaultLoadout());
	});

	it("falls back to the default loadout texture when a bake fails", async () => {
		const get = vi
			.fn()
			.mockRejectedValueOnce(new Error("bake failed"))
			.mockResolvedValueOnce({ hash: "d", image: stripe });
		vi.mocked(getBakeCache).mockReturnValue({ get } as never);

		const texture = await loadAvatarTexture(humanLoadout, false);

		expect(get).toHaveBeenCalledTimes(2);
		expect(get.mock.calls[1][0]).toEqual(defaultLoadout());
		expect(texture).toBeInstanceOf(CanvasTexture);
	});

	describe("sharing", () => {
		it("builds one canvas for N frame advances on one look", async () => {
			const get = vi.fn().mockResolvedValue({ hash: "h", image: stripe });
			vi.mocked(getBakeCache).mockReturnValue({ get } as never);
			const toCanvas = vi.spyOn(browser, "toCanvas");

			const texture = await loadAvatarTexture(humanLoadout, false);
			for (let frame = 1; frame <= 20; frame++)
				texture.offset.x = (frame % FRAME_COUNT) / FRAME_COUNT;

			expect(toCanvas).toHaveBeenCalledTimes(1);
		});

		it("shares the pixels between seats with the same look but not the frame", async () => {
			const get = vi.fn().mockResolvedValue({ hash: "h", image: stripe });
			vi.mocked(getBakeCache).mockReturnValue({ get } as never);
			const toCanvas = vi.spyOn(browser, "toCanvas");

			const [first, second] = await Promise.all([
				loadAvatarTexture(humanLoadout, false),
				loadAvatarTexture(structuredClone(humanLoadout), false)
			]);
			first.offset.x = 2 / FRAME_COUNT;

			expect(toCanvas).toHaveBeenCalledTimes(1);
			expect(second).not.toBe(first);
			expect(second.source).toBe(first.source);
			expect(second.offset.x).toBe(0);
			expect(second.repeat.x).toBeCloseTo(1 / FRAME_COUNT);
		});

		it("shares one bot strip across bot seats and keeps looks apart", async () => {
			const get = vi.fn().mockResolvedValue({ hash: "h", image: stripe });
			vi.mocked(getBakeCache).mockReturnValue({ get } as never);
			vi.mocked(decodePng).mockResolvedValue(stripe);
			const toCanvas = vi.spyOn(browser, "toCanvas");

			const bots = await Promise.all([1, 2, 3].map(() => loadAvatarTexture(null, true)));
			expect(toCanvas).toHaveBeenCalledTimes(1);
			expect(bots[1].source).toBe(bots[0].source);

			await loadAvatarTexture({ ...humanLoadout, skin: "basic:blue" }, false);
			await loadAvatarTexture(humanLoadout, false);
			expect(toCanvas).toHaveBeenCalledTimes(3);
		});
	});

	describe("eviction", () => {
		it("keeps an evicted strip alive for its holder and disposes it afterwards", async () => {
			const get = vi.fn().mockResolvedValue({ hash: "h", image: stripe });
			vi.mocked(getBakeCache).mockReturnValue({ get } as never);
			const disposeSpy = vi.spyOn(CanvasTexture.prototype, "dispose");

			const holder = await loadAvatarTexture(humanLoadout, false);
			const sharedSource = holder.source;

			// Fill the cache past its limit; the look of `holder` goes first.
			for (let step = 0; step <= SHARED_STRIP_LIMIT; step++)
				await loadAvatarTexture({ ...humanLoadout, skin: `basic:${step}` }, false);

			const sharedDisposed = () =>
				(disposeSpy.mock.contexts as CanvasTexture[]).some(
					(texture) => texture !== holder && texture.source === sharedSource
				);
			expect(sharedDisposed()).toBe(false);

			holder.dispose();

			expect(sharedDisposed()).toBe(true);
		});
	});
});
