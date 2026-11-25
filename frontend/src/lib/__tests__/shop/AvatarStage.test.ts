// The 3D avatar stage: the WebGL fallback, the baked strip texture, the static
// pose and the 5-frame bob clock. Threlte is mocked the way the other three
// tests mock it (T as a passthrough component), and the texture helper is a
// fake so the component runs without a real bake.

import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import { cleanup, fireEvent, render } from "@testing-library/svelte";
import { flushSync } from "svelte";
import MockThrelte from "$lib/__tests__/components/MockThrelte.svelte";
import { defaultLoadout } from "$lib/avatar/defaultLoadout";
import { FRAME_COUNT, FRAME_MS, type Loadout } from "$lib/avatar/types";
import { storeGame } from "$stores/game.svelte";

const { loadAvatarTexture, invalidate } = vi.hoisted(() => ({
	loadAvatarTexture: vi.fn(),
	invalidate: vi.fn()
}));

vi.mock("@threlte/core", () => ({
	Canvas: MockThrelte,
	T: new Proxy(
		{},
		{
			get: () => MockThrelte
		}
	),
	useThrelte: () => ({ invalidate })
}));

vi.mock("$components/game/three/avatarTexture", async (importOriginal) => ({
	...(await importOriginal<typeof import("$components/game/three/avatarTexture")>()),
	loadAvatarTexture
}));

// The fallback Avatar must not start a real bake in jsdom.
vi.mock("$lib/avatar/useBakedAvatar.svelte", () => ({
	createBakedAvatar: () => ({ url: null, set: vi.fn(), destroy: vi.fn() })
}));

import AvatarStage from "$components/shop/AvatarStage.svelte";

interface FakeTexture {
	offset: { x: number };
	dispose: ReturnType<typeof vi.fn>;
	needsUpdate: boolean;
}

function makeTexture(): FakeTexture {
	return { offset: { x: 0 }, dispose: vi.fn(), needsUpdate: false };
}

function mockContext(present: boolean): void {
	vi.spyOn(HTMLCanvasElement.prototype, "getContext").mockImplementation(function (
		this: HTMLCanvasElement,
		type: string
	) {
		return (present && type === "webgl2" ? {} : null) as unknown as RenderingContext | null;
	} as unknown as HTMLCanvasElement["getContext"]);
}

function settle(): Promise<void> {
	return new Promise((resolve) => setTimeout(resolve, 0));
}

let rafCallbacks: FrameRequestCallback[] = [];

function runFrame(timeMs: number): void {
	const callback = rafCallbacks[rafCallbacks.length - 1];
	callback(timeMs);
	flushSync();
}

function loadout(skin: string): Loadout {
	return { ...defaultLoadout(), skin };
}

beforeEach(() => {
	loadAvatarTexture.mockReset();
	loadAvatarTexture.mockImplementation(async () => makeTexture());
	invalidate.mockReset();
	rafCallbacks = [];
	vi.stubGlobal(
		"requestAnimationFrame",
		vi.fn((callback: FrameRequestCallback) => {
			rafCallbacks.push(callback);
			return rafCallbacks.length;
		})
	);
	vi.stubGlobal("cancelAnimationFrame", vi.fn());
});

afterEach(() => {
	cleanup();
	vi.restoreAllMocks();
	vi.unstubAllGlobals();
	delete (document as { hidden?: boolean }).hidden;
});

describe("AvatarStage", () => {
	it("renders the fallback Avatar and no canvas without WebGL", () => {
		mockContext(false);

		const { container } = render(AvatarStage, { props: { loadout: loadout("basic:red") } });
		flushSync();

		expect(container.querySelector("canvas")).toBeNull();
		expect(container.querySelector(".avatar-stage-fallback")).toBeTruthy();
		expect(container.querySelector(".avatar-placeholder")).toBeTruthy();
		expect(requestAnimationFrame).not.toHaveBeenCalled();
	});

	it("shows the fallback sprite until the baked texture is ready", async () => {
		mockContext(true);
		let resolveTexture!: (value: FakeTexture) => void;
		loadAvatarTexture.mockImplementation(
			() =>
				new Promise<FakeTexture>((resolve) => {
					resolveTexture = resolve;
				})
		);

		const { container } = render(AvatarStage, { props: { loadout: loadout("basic:red") } });
		flushSync();

		expect(container.querySelector(".avatar-stage-fallback")).toBeTruthy();
		expect(container.querySelector(".avatar-placeholder")).toBeTruthy();

		resolveTexture(makeTexture());
		await settle();
		flushSync();

		expect(container.querySelector(".avatar-stage-fallback")).toBeNull();
	});

	it("loads a texture for the loadout and reloads it when the loadout changes", async () => {
		mockContext(true);
		const first = loadout("basic:red");
		const second = loadout("basic:blue");

		const { rerender } = render(AvatarStage, { props: { loadout: first } });
		await settle();

		expect(loadAvatarTexture).toHaveBeenCalledWith(first, false);

		await rerender({ loadout: second });
		await settle();

		expect(loadAvatarTexture).toHaveBeenCalledWith(second, false);
	});

	it("passes the bot flag to the texture helper", async () => {
		mockContext(true);

		render(AvatarStage, { props: { loadout: null, bot: true } });
		await settle();

		expect(loadAvatarTexture).toHaveBeenCalledWith(null, true);
	});

	it("is a static pose: dragging does not turn the avatar", async () => {
		mockContext(true);

		const { container } = render(AvatarStage, { props: { loadout: loadout("basic:red") } });
		flushSync();
		const stage = container.querySelector<HTMLElement>(".avatar-stage")!;

		await fireEvent.pointerDown(stage, { button: 0, clientX: 100 });
		await fireEvent.pointerMove(stage, { clientX: 900 });
		expect(stage.hasAttribute("data-angle")).toBe(false);

		await fireEvent.pointerUp(stage);
	});

	it("advances the frame on the 120 ms clock and stops when hidden", async () => {
		mockContext(true);

		const { container } = render(AvatarStage, { props: { loadout: loadout("basic:red") } });
		flushSync();
		await settle();

		const texture = (await loadAvatarTexture.mock.results[0].value) as FakeTexture;
		const stage = container.querySelector<HTMLElement>(".avatar-stage")!;
		expect(stage.getAttribute("data-frame")).toBe("0");

		runFrame(0);
		runFrame(120);
		expect(stage.getAttribute("data-frame")).toBe("1");
		expect(texture.offset.x).toBeCloseTo(1 / 5);

		runFrame(240);
		expect(stage.getAttribute("data-frame")).toBe("2");

		const scheduled = rafCallbacks.length;
		Object.defineProperty(document, "hidden", { configurable: true, value: true });
		document.dispatchEvent(new Event("visibilitychange"));

		expect(cancelAnimationFrame).toHaveBeenCalled();
		expect(rafCallbacks.length).toBe(scheduled);
	});

	it("asks Threlte for a new render on every frame step", async () => {
		mockContext(true);
		render(AvatarStage, { props: { loadout: loadout("basic:red") } });
		flushSync();
		await settle();
		invalidate.mockClear();

		runFrame(0);
		runFrame(120);
		runFrame(240);
		expect(invalidate).toHaveBeenCalledTimes(2);
	});

	it("shows one still frame under reduced motion", async () => {
		mockContext(true);
		vi.spyOn(window, "matchMedia").mockReturnValue({ matches: true } as MediaQueryList);
		const { container } = render(AvatarStage, { props: { loadout: loadout("basic:red") } });
		flushSync();
		await settle();

		expect(requestAnimationFrame).not.toHaveBeenCalled();
		expect(container.querySelector(".avatar-stage")?.getAttribute("data-frame")).toBe("0");
	});

	it("scales the strip by a whole pixel factor", () => {
		mockContext(true);
		const { container } = render(AvatarStage, { props: { loadout: loadout("basic:red") } });
		flushSync();
		expect(container.querySelector(".avatar-stage")?.getAttribute("data-pixel-scale")).toBe("1");
	});
});

describe("AvatarStage bob loop gate", () => {
	let observerCallback: IntersectionObserverCallback | null = null;
	const disconnect = vi.fn();

	function setOnScreen(isIntersecting: boolean): void {
		observerCallback?.(
			[{ isIntersecting } as IntersectionObserverEntry],
			{} as IntersectionObserver
		);
	}

	/** Frames the loop asks for while the callback keeps being fed. */
	function requestedFramesAfter(action: () => void): number {
		const raf = vi.mocked(requestAnimationFrame);
		raf.mockClear();
		action();
		flushSync();
		rafCallbacks.at(-1)?.(5000);
		return raf.mock.calls.length;
	}

	async function mountStage(): Promise<HTMLElement> {
		mockContext(true);
		const { container } = render(AvatarStage, { props: { loadout: loadout("basic:red") } });
		flushSync();
		await settle();
		return container.querySelector<HTMLElement>(".avatar-stage")!;
	}

	beforeEach(() => {
		observerCallback = null;
		disconnect.mockClear();
		vi.stubGlobal(
			"IntersectionObserver",
			class {
				constructor(callback: IntersectionObserverCallback) {
					observerCallback = callback;
				}
				observe = vi.fn();
				disconnect = disconnect;
			}
		);
	});

	afterEach(() => {
		storeGame.state = null;
	});

	it("stops the bob when the stage leaves the screen and resumes on return", async () => {
		const stage = await mountStage();
		expect(requestedFramesAfter(() => {})).toBe(1);

		expect(requestedFramesAfter(() => setOnScreen(false))).toBe(0);
		expect(cancelAnimationFrame).toHaveBeenCalled();

		expect(requestedFramesAfter(() => setOnScreen(true))).toBe(2);

		const advanced = Number(stage.getAttribute("data-frame"));
		runFrame(5000);
		runFrame(5000 + FRAME_MS);
		expect(Number(stage.getAttribute("data-frame"))).toBe((advanced + 1) % FRAME_COUNT);
	});

	it("holds the frame while off screen", async () => {
		const stage = await mountStage();
		setOnScreen(false);
		flushSync();

		const held = stage.getAttribute("data-frame");
		const scheduled = rafCallbacks.length;
		document.dispatchEvent(new Event("visibilitychange"));

		expect(rafCallbacks.length).toBe(scheduled);
		expect(stage.getAttribute("data-frame")).toBe(held);
	});

	it("stops the bob while a match runs and resumes when it ends", async () => {
		await mountStage();

		expect(
			requestedFramesAfter(() => {
				storeGame.state = { is_over: false } as never;
			})
		).toBe(0);

		expect(
			requestedFramesAfter(() => {
				storeGame.state = null;
			})
		).toBe(2);
	});

	it("disconnects the observer on unmount", async () => {
		mockContext(true);
		const { unmount } = render(AvatarStage, { props: { loadout: loadout("basic:red") } });
		flushSync();
		unmount();

		expect(disconnect).toHaveBeenCalled();
	});
});
