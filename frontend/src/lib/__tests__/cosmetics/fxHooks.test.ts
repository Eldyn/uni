import { describe, it, expect, vi, afterEach } from "vitest";
import {
	createWinFxLatch,
	didLocalPlayerWin,
	fireCosmeticFx,
	registerFxHandler
} from "$lib/cosmetics/fxHooks";
import type { CosmeticView, TableLook } from "$lib/cosmetics/cosmeticView.svelte";
import type { MatchEventBeat } from "$stores/matchEventMap";

const EMPTY_LOOK: TableLook = {
	card_face: null,
	card_back: null,
	playmat: null,
	background: null,
	fx_draw: null,
	fx_win: null
};

function viewWith(look: Partial<TableLook>): CosmeticView {
	return { look: { ...EMPTY_LOOK, ...look } };
}

const drawBeat: MatchEventBeat = {
	seq: 3,
	kind: "draw",
	player: "me",
	count: 1,
	sourcePile: "draw",
	cardIds: [7],
	handSizeAfter: 6
} as MatchEventBeat;

const unregisters: Array<() => void> = [];
function register(...args: Parameters<typeof registerFxHandler>): void {
	unregisters.push(registerFxHandler(...args));
}

afterEach(() => {
	while (unregisters.length > 0) unregisters.pop()!();
});

describe("fireCosmeticFx", () => {
	it("returns false when no fx item is in the look", () => {
		const handler = vi.fn();
		register("uni:fx_sparks", "draw", handler);

		expect(fireCosmeticFx("draw", viewWith({}), { beat: drawBeat })).toBe(false);
		expect(handler).not.toHaveBeenCalled();
	});

	it("returns false for an item with no handler", () => {
		expect(fireCosmeticFx("draw", viewWith({ fx_draw: "uni:fx_sparks" }))).toBe(false);
	});

	it("calls the handler of the item in the matching slot with the item id and beat", () => {
		const drawHandler = vi.fn();
		const winHandler = vi.fn();
		register("uni:fx_sparks", "draw", drawHandler);
		register("uni:fx_sparks", "win", winHandler);

		const view = viewWith({ fx_draw: "uni:fx_sparks" });
		expect(fireCosmeticFx("draw", view, { beat: drawBeat })).toBe(true);

		expect(drawHandler).toHaveBeenCalledTimes(1);
		expect(drawHandler).toHaveBeenCalledWith({ itemId: "uni:fx_sparks", beat: drawBeat });
		expect(winHandler).not.toHaveBeenCalled();
	});

	it("reads fx_win for a win", () => {
		const handler = vi.fn();
		register("uni:fx_confetti", "win", handler);

		expect(fireCosmeticFx("win", viewWith({ fx_win: "uni:fx_confetti" }))).toBe(true);
		expect(handler).toHaveBeenCalledWith({ itemId: "uni:fx_confetti" });
		expect(fireCosmeticFx("win", viewWith({ fx_draw: "uni:fx_confetti" }))).toBe(false);
	});

	it("stops calling a handler once it is unregistered", () => {
		const handler = vi.fn();
		const unregister = registerFxHandler("uni:fx_sparks", "draw", handler);
		unregister();

		expect(fireCosmeticFx("draw", viewWith({ fx_draw: "uni:fx_sparks" }))).toBe(false);
		expect(handler).not.toHaveBeenCalled();
	});

	it("keeps a newer handler when an older registration is removed", () => {
		const older = vi.fn();
		const newer = vi.fn();
		const unregisterOlder = registerFxHandler("uni:fx_sparks", "draw", older);
		register("uni:fx_sparks", "draw", newer);
		unregisterOlder();

		expect(fireCosmeticFx("draw", viewWith({ fx_draw: "uni:fx_sparks" }))).toBe(true);
		expect(newer).toHaveBeenCalledTimes(1);
		expect(older).not.toHaveBeenCalled();
	});

	it("contains a handler that throws", () => {
		const warn = vi.spyOn(console, "warn").mockImplementation(() => {});
		register("uni:fx_sparks", "draw", () => {
			throw new Error("boom");
		});

		expect(() => fireCosmeticFx("draw", viewWith({ fx_draw: "uni:fx_sparks" }))).not.toThrow();
		expect(fireCosmeticFx("draw", viewWith({ fx_draw: "uni:fx_sparks" }))).toBe(false);
		warn.mockRestore();
	});
});

describe("didLocalPlayerWin", () => {
	it("is false while the match runs or without a state", () => {
		expect(didLocalPlayerWin(null, "me", null)).toBe(false);
		expect(didLocalPlayerWin({ is_over: false, winner: "me" }, "me", null)).toBe(false);
	});

	it("is true only for the local winner of a finished match", () => {
		expect(didLocalPlayerWin({ is_over: true, winner: "me" }, "me", null)).toBe(true);
		expect(didLocalPlayerWin({ is_over: true, winner: "bob" }, "me", null)).toBe(false);
		expect(didLocalPlayerWin({ is_over: true }, "me", null)).toBe(false);
	});

	it("uses the race outcome in race mode", () => {
		const race = { is_over: true, mode: "race", winner: "bob" };
		expect(didLocalPlayerWin(race, "me", "win")).toBe(true);
		expect(didLocalPlayerWin(race, "me", "lose")).toBe(false);
		expect(didLocalPlayerWin(race, "me", null)).toBe(false);
	});
});

describe("createWinFxLatch", () => {
	it("fires once per win and again only after the win ended", () => {
		const onWin = vi.fn();
		const update = createWinFxLatch(onWin);

		update(false);
		update(true);
		update(true);
		update(true);
		expect(onWin).toHaveBeenCalledTimes(1);

		update(false);
		update(true);
		expect(onWin).toHaveBeenCalledTimes(2);
	});
});
