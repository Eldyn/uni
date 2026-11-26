// The lobby shares the browse backdrop. jsdom has no WebGL, so one path is
// driven by a fake WebGL2 context and the other is the real no-context path.

import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import { cleanup, render } from "@testing-library/svelte";
import { flushSync } from "svelte";

const { leave } = vi.hoisted(() => ({ leave: vi.fn() }));

vi.mock("$stores/auth.svelte", () => ({ storeAuth: { username: "eldyn" } }));
vi.mock("$stores/chat.svelte", () => ({
	chatStore: { friends: [], selectChannel: vi.fn(), open: vi.fn() }
}));
vi.mock("$stores/lobby.svelte", () => ({
	storeLobby: {
		current: {
			invite_code: "ABCD",
			host: "eldyn",
			name: "eldyn's game",
			members: [
				{ username: "eldyn", is_connected: true, is_host: true, is_bot: false, is_ready: false }
			],
			settings: { max_players: 4, bot_count: 0 }
		},
		startEligibility: { canStart: false, reason: "Waiting on players" },
		toggleReady: vi.fn(),
		updateSettings: vi.fn(),
		startMatch: vi.fn(),
		leave,
		isLoadingStart: false
	}
}));
vi.mock("$stores/game.svelte", () => ({ storeGame: { state: null, inMatch: false } }));

import LobbyScreen from "$components/lobby/LobbyScreen.svelte";

/** Minimal WebGL2 stand-in: ShopBackdrop only needs these calls to go ready. */
function fakeWebgl2(): WebGL2RenderingContext {
	const noop = vi.fn();
	const gl = {
		TRIANGLES: 4,
		ARRAY_BUFFER: 34962,
		STATIC_DRAW: 35044,
		FLOAT: 5126,
		COMPILE_STATUS: 35713,
		LINK_STATUS: 35714,
		TEXTURE_2D: 3553,
		TEXTURE0: 33984,
		TEXTURE1: 33985,
		TEXTURE2: 33986,
		RGBA: 6408,
		UNSIGNED_BYTE: 5121,
		TEXTURE_MIN_FILTER: 10241,
		TEXTURE_MAG_FILTER: 10240,
		TEXTURE_WRAP_S: 10242,
		TEXTURE_WRAP_T: 10243,
		NEAREST: 9728,
		CLAMP_TO_EDGE: 33071,
		createShader: vi.fn(() => ({})),
		shaderSource: noop,
		compileShader: noop,
		getShaderParameter: vi.fn(() => true),
		getShaderInfoLog: vi.fn(() => ""),
		deleteShader: noop,
		createProgram: vi.fn(() => ({})),
		attachShader: noop,
		linkProgram: noop,
		deleteProgram: noop,
		getProgramParameter: vi.fn(() => true),
		getProgramInfoLog: vi.fn(() => ""),
		createBuffer: vi.fn(() => ({})),
		bindBuffer: noop,
		bufferData: noop,
		getAttribLocation: vi.fn(() => 0),
		enableVertexAttribArray: noop,
		vertexAttribPointer: noop,
		useProgram: noop,
		getUniformLocation: vi.fn((_program: unknown, name: string) => ({ name })),
		uniform1f: noop,
		uniform1i: noop,
		uniform2f: noop,
		uniform3f: noop,
		uniform4f: noop,
		uniform4fv: noop,
		viewport: noop,
		drawArrays: noop,
		activeTexture: noop,
		createTexture: vi.fn(() => ({})),
		bindTexture: noop,
		texParameteri: noop,
		texImage2D: noop,
		deleteTexture: noop,
		getExtension: vi.fn((name: string) =>
			name === "WEBGL_lose_context" ? { loseContext: noop } : null
		)
	} as unknown as WebGL2RenderingContext;
	return gl;
}

function mockContext(gl: WebGL2RenderingContext | null): void {
	vi.spyOn(HTMLCanvasElement.prototype, "getContext").mockImplementation(function (
		this: HTMLCanvasElement,
		type: string
	) {
		return type === "webgl2" ? gl : null;
	} as unknown as HTMLCanvasElement["getContext"]);
}

describe("LobbyScreen over the shared backdrop", () => {
	beforeEach(() => {
		vi.stubGlobal(
			"requestAnimationFrame",
			vi.fn(() => 1)
		);
		vi.stubGlobal("cancelAnimationFrame", vi.fn());
	});

	afterEach(() => {
		cleanup();
		vi.restoreAllMocks();
		vi.unstubAllGlobals();
	});

	it("mounts the browse backdrop behind the lobby with the same dim", () => {
		mockContext(fakeWebgl2());
		const { container } = render(LobbyScreen);
		flushSync();

		const backdrop = container.querySelector<HTMLElement>(".shop-backdrop");
		expect(backdrop).toBeInTheDocument();
		expect(backdrop?.getAttribute("data-webgl")).toBe("true");
		expect(container.querySelector("canvas")).toBeInTheDocument();

		const content = container.querySelector<HTMLElement>('[data-testid="lobby-content"]');
		expect(content).toBeInTheDocument();
		expect(content?.classList.contains("relative")).toBe(true);
		expect(content?.classList.contains("z-1")).toBe(true);
		expect(
			backdrop!.compareDocumentPosition(content!) & Node.DOCUMENT_POSITION_FOLLOWING
		).toBeTruthy();

		// The static image stays as the host's fallback; the shader paints over it.
		const host = container.firstElementChild as HTMLElement;
		expect(host.getAttribute("style")).toContain("/assets/bg_full.png");
	});

	it("keeps bg_full.png as the fallback when the shader cannot run", () => {
		mockContext(null);
		const { container } = render(LobbyScreen);
		flushSync();

		const backdrop = container.querySelector<HTMLElement>(".shop-backdrop");
		expect(backdrop).toBeInTheDocument();
		expect(backdrop?.getAttribute("data-webgl")).toBe("false");
		expect(container.querySelector("canvas")).toBeNull();
		expect(getComputedStyle(backdrop!).display).toBe("none");

		const host = container.firstElementChild as HTMLElement;
		expect(host.getAttribute("style")).toContain("/assets/bg_full.png");
	});
});
