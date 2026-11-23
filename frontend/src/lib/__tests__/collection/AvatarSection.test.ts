// The collection's Avatar section: the slot list landing, the slot grid with
// its icon strip, equip-on-tap with save and revert, try-on with Buy, the
// colour row, blocked slots and the guest view. The economy, auth and
// navigation stores are mocked; the real avatar store is used with a spied
// save. WebGL is absent, so the real AvatarStage renders its fallback.

import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import { cleanup, fireEvent, render, screen, within } from "@testing-library/svelte";
import { flushSync } from "svelte";
import MockThrelte from "$lib/__tests__/components/MockThrelte.svelte";
import AvatarSection from "$components/collection/AvatarSection.svelte";
import sectionSource from "../../components/collection/AvatarSection.svelte?raw";
import pickerSource from "../../components/wardrobe/PalettePicker.svelte?raw";
import colourRowSource from "../../components/wardrobe/ColourRow.svelte?raw";
import { setShopBackend } from "$lib/stores/shop.svelte";
import { setCatalogueForTest } from "$lib/avatar/catalogue";
import { storeTileMode } from "$lib/collection/tileMode.svelte";
import { avatarFixture } from "$lib/__tests__/avatar/avatarFixture";
import type { Loadout } from "$lib/avatar/types";
import type { AvatarSaveResult } from "$stores/avatar.svelte";
import { storeAvatar } from "$stores/avatar.svelte";

vi.mock("@threlte/core", () => ({
	Canvas: MockThrelte,
	T: new Proxy({}, { get: () => MockThrelte })
}));

const STARTERS = ["uni:round", "uni:eyes_dot", "uni:mouth_smile"];

const { shopMock } = vi.hoisted(() => ({
	shopMock: {
		balance: 1500,
		owned: new Set<string>(),
		buy: vi.fn(),
		fetchMine: vi.fn(),
		needsLogin: false
	}
}));

const { storeAuth } = vi.hoisted(() => ({
	storeAuth: { isGuest: false, isLoggedIn: true }
}));

vi.mock("$stores/auth.svelte", () => ({ storeAuth }));

const { storeNavigation } = vi.hoisted(() => ({
	storeNavigation: { goto: vi.fn(), gotoAuth: vi.fn(), setLeaveGuard: vi.fn() }
}));

vi.mock("$stores/navigation.svelte", () => ({ storeNavigation }));

const { bakeSet } = vi.hoisted(() => ({ bakeSet: vi.fn() }));

vi.mock("$lib/avatar/useBakedAvatar.svelte", () => ({
	createBakedAvatar: () => ({
		get url() {
			return "blob:collection";
		},
		set: bakeSet,
		destroy: vi.fn()
	})
}));

function savedLook(slots: Loadout["slots"] = {}): Loadout {
	return {
		shape: "uni:round",
		skin: "basic:red",
		slots: {
			eyes: { item: "uni:eyes_dot", colours: ["basic:red"] },
			mouth: { item: "uni:mouth_smile", colours: ["basic:red"] },
			...slots
		}
	};
}

function row(container: HTMLElement, slot: string): HTMLElement {
	const found = container.querySelector<HTMLElement>(`.slot-row[data-slot="${slot}"]`);
	if (!found) throw new Error(`no row for ${slot}`);
	return found;
}

function tile(container: HTMLElement, id: string): HTMLElement {
	const found = container.querySelector<HTMLElement>(`.collection-tile[data-item-id="${id}"]`);
	if (!found) throw new Error(`no tile for ${id}`);
	return found;
}

function stageOf(element: HTMLElement): HTMLElement {
	const found = element.querySelector<HTMLElement>(".item-stage");
	if (!found) throw new Error("no item stage");
	return found;
}

function deferred<T>(): { promise: Promise<T>; resolve: (value: T) => void } {
	let resolve!: (value: T) => void;
	const promise = new Promise<T>((done) => (resolve = done));
	return { promise, resolve };
}

/** Lets every pending save continuation run. */
async function settle(): Promise<void> {
	await new Promise((done) => setTimeout(done, 0));
	flushSync();
}

function savedCalls(): Loadout[] {
	return vi.mocked(storeAvatar.save).mock.calls.map((call) => call[0]);
}

function saveButton(): HTMLElement {
	return screen.getByRole("button", { name: "Save colours" });
}

async function pickSwatch(container: HTMLElement, id: string): Promise<void> {
	const found = container.querySelector<HTMLElement>(`.colour-swatch[data-swatch-id="${id}"]`);
	if (!found) throw new Error(`no swatch ${id}`);
	await fireEvent.click(found);
	flushSync();
}

/** The leave guard the section registered last. */
function leaveGuard(): (to: string) => boolean {
	const calls = storeNavigation.setLeaveGuard.mock.calls;
	const guard = calls.at(-1)?.[0] as ((to: string) => boolean) | null | undefined;
	if (!guard) throw new Error("no leave guard set");
	return guard;
}

async function openSlot(container: HTMLElement, slot: string): Promise<void> {
	await fireEvent.click(row(container, slot));
	flushSync();
}

beforeEach(() => {
	vi.spyOn(HTMLCanvasElement.prototype, "getContext").mockReturnValue(null);
	setCatalogueForTest(avatarFixture());
	setShopBackend(shopMock);
	shopMock.owned = new Set(STARTERS);
	shopMock.balance = 1500;
	shopMock.buy.mockReset();
	shopMock.fetchMine.mockReset();
	(shopMock as { status?: string }).status = "idle";
	storeAuth.isGuest = false;
	storeAuth.isLoggedIn = true;
	storeAvatar.loadout = savedLook();
	storeAvatar.status = "ready";
	vi.spyOn(storeAvatar, "save").mockResolvedValue({ ok: true });
	vi.spyOn(storeAvatar, "fetchMine").mockResolvedValue(undefined);
	storeNavigation.goto.mockReset();
	storeNavigation.gotoAuth.mockReset();
	storeNavigation.setLeaveGuard.mockReset();
	bakeSet.mockReset();
	storeTileMode.reset();
});

afterEach(() => {
	cleanup();
	vi.restoreAllMocks();
});

describe("AvatarSection landing", () => {
	it("lists the eight slots with owned counts and the equipped thumbnail or None", () => {
		shopMock.owned = new Set([...STARTERS, "uni:hat_cap"]);
		storeAvatar.loadout = savedLook({ head_top: { item: "uni:hat_cap", colours: [] } });
		const { container } = render(AvatarSection);
		flushSync();

		const rows = [...container.querySelectorAll<HTMLElement>(".slot-row")];
		expect(rows.map((entry) => entry.dataset.slot)).toEqual([
			"shape",
			"eyes",
			"mouth",
			"head_top",
			"mask",
			"bodywear",
			"set",
			"motif"
		]);
		expect(row(container, "eyes")).toHaveTextContent("Eyes");
		expect(row(container, "eyes").querySelector(".slot-row-count")).toHaveTextContent("1/2");
		expect(row(container, "head_top").querySelector(".slot-row-count")).toHaveTextContent("1/2");
		expect(row(container, "mask").querySelector(".slot-row-count")).toHaveTextContent("0/1");
		expect(
			row(container, "head_top").querySelector("[data-thumb-id]")?.getAttribute("data-thumb-id")
		).toBe("uni:hat_cap");
		expect(row(container, "mask").querySelector("[data-thumb-id]")).toBeNull();
		expect(row(container, "mask")).toHaveTextContent("None");
	});

	it("leaves the stage on the backdrop the screen already paints", () => {
		const { container } = render(AvatarSection);
		flushSync();

		const section = container.querySelector<HTMLElement>(".avatar-section");
		const band = container.querySelector<HTMLElement>(".avatar-stage-band");
		expect(section?.getAttribute("style")).toBeNull();
		expect(band?.getAttribute("style")).toBeNull();
	});

	it("opens a slot with its icon strip and Featured, Owned and All blocks", async () => {
		const catalogue = avatarFixture();
		catalogue.curation.hero = ["uni:eyes_wide"];
		setCatalogueForTest(catalogue);
		const { container } = render(AvatarSection);
		flushSync();

		await openSlot(container, "eyes");

		expect(container.querySelector(".slot-row")).toBeNull();
		const strip = screen.getByRole("tablist");
		expect(within(strip).getAllByRole("tab")).toHaveLength(8);
		expect(within(strip).getByRole("tab", { name: "Eyes" })).toHaveAttribute(
			"aria-selected",
			"true"
		);
		for (const title of ["Featured", "Owned", "All"]) {
			expect(screen.getByRole("heading", { name: title })).toBeInTheDocument();
		}
		expect(container.querySelector(".avatar-stage")).not.toBeNull();
	});

	it("reports the slot it opens and jumps sideways through the strip", async () => {
		const onslotchange = vi.fn();
		const { container } = render(AvatarSection, { props: { onslotchange } });
		flushSync();

		await openSlot(container, "eyes");
		expect(onslotchange).toHaveBeenLastCalledWith("eyes");

		await fireEvent.click(screen.getByRole("tab", { name: "Hat" }));
		expect(onslotchange).toHaveBeenLastCalledWith("head_top");
		expect(tile(container, "uni:hat_cap")).toBeInTheDocument();

		await fireEvent.click(screen.getByRole("button", { name: /all parts/i }));
		expect(onslotchange).toHaveBeenLastCalledWith(null);
		expect(container.querySelectorAll(".slot-row")).toHaveLength(8);
	});

	it("resets the selection when the parent changes the active slot", async () => {
		const { container, rerender } = render(AvatarSection, { props: { activeSlot: "eyes" } });
		flushSync();
		await fireEvent.click(tile(container, "uni:eyes_wide"));
		expect(tile(container, "uni:eyes_wide")).toHaveAttribute("aria-pressed", "true");

		await rerender({ activeSlot: null });
		expect(container.querySelectorAll(".slot-row")).toHaveLength(8);

		await rerender({ activeSlot: "eyes" });
		expect(tile(container, "uni:eyes_wide")).toHaveAttribute("aria-pressed", "false");
	});

	it("starts on the active slot", () => {
		const { container } = render(AvatarSection, { props: { activeSlot: "mouth" } });
		flushSync();
		expect(screen.getByRole("tab", { name: "Mouth" })).toHaveAttribute("aria-selected", "true");
		expect(tile(container, "uni:mouth_smile")).toBeInTheDocument();
	});
});

describe("AvatarSection slot grid", () => {
	it("gives an optional slot a None tile and the required shape slot none", async () => {
		const { container } = render(AvatarSection, { props: { activeSlot: "shape" } });
		flushSync();
		expect(container.querySelector(".none-tile")).toBeNull();

		await fireEvent.click(screen.getByRole("tab", { name: "Mask" }));
		expect(container.querySelector(".none-tile")).not.toBeNull();
	});

	it("leads a required slot's Owned grid with its starter, marked Default", async () => {
		shopMock.owned = new Set([...STARTERS, "uni:eyes_wide"]);
		storeAvatar.loadout = savedLook({ eyes: { item: "uni:eyes_wide", colours: [] } });
		const { container } = render(AvatarSection, { props: { activeSlot: "eyes" } });
		flushSync();

		const owned = screen.getByRole("heading", { name: "Owned" }).closest("section")!;
		const ids = [...owned.querySelectorAll<HTMLElement>("[data-item-id]")].map(
			(entry) => entry.dataset.itemId
		);
		expect(ids[0]).toBe("uni:eyes_dot");
		expect(tile(container, "uni:eyes_dot").querySelector(".tile-default")).toHaveTextContent(
			"Default"
		);
		expect(tile(container, "uni:eyes_dot").getAttribute("aria-label")).toMatch(/default/i);
		expect(tile(container, "uni:eyes_wide").querySelector(".tile-default")).toBeNull();
		expect(container.querySelector(".none-tile")).toBeNull();

		await fireEvent.click(tile(container, "uni:eyes_dot"));
		await vi.waitFor(() => expect(storeAvatar.save).toHaveBeenCalledTimes(1));
		expect(savedCalls()[0].slots.eyes?.item).toBe("uni:eyes_dot");
	});

	it("keeps the None tile first for an optional slot", () => {
		shopMock.owned = new Set([...STARTERS, "uni:hat_cap"]);
		const { container } = render(AvatarSection, { props: { activeSlot: "head_top" } });
		flushSync();

		const owned = screen.getByRole("heading", { name: "Owned" }).closest("section")!;
		expect(owned.querySelector(".collection-slot button")).toHaveClass("none-tile");
		expect(container.querySelector(".tile-default")).toBeNull();
	});

	it("equips an owned tile and saves the new loadout once", async () => {
		shopMock.owned = new Set([...STARTERS, "uni:hat_cap"]);
		const { container } = render(AvatarSection, { props: { activeSlot: "head_top" } });
		flushSync();

		await fireEvent.click(tile(container, "uni:hat_cap"));

		await vi.waitFor(() => expect(storeAvatar.save).toHaveBeenCalledTimes(1));
		expect(savedCalls()[0].slots.head_top?.item).toBe("uni:hat_cap");
		expect(tile(container, "uni:hat_cap")).toHaveAttribute("data-equipped", "true");
		expect(screen.getByRole("button", { name: "Equipped" })).toBeDisabled();
	});

	it("reverts the draft and shows an error when the save fails", async () => {
		shopMock.owned = new Set([...STARTERS, "uni:hat_cap"]);
		vi.mocked(storeAvatar.save).mockResolvedValue({ ok: false, code: "network" });
		const { container } = render(AvatarSection, { props: { activeSlot: "head_top" } });
		flushSync();

		await fireEvent.click(tile(container, "uni:hat_cap"));

		await vi.waitFor(() =>
			expect(screen.getByRole("alert")).toHaveTextContent("Could not save your look.")
		);
		expect(tile(container, "uni:hat_cap")).toHaveAttribute("data-equipped", "false");
		expect(container.querySelector(".none-tile")).toHaveAttribute("data-equipped", "true");
	});

	it("ignores an earlier failed save once a later save succeeds", async () => {
		shopMock.owned = new Set([...STARTERS, "uni:hat_cap", "uni:hat_float"]);
		const first = deferred<AvatarSaveResult>();
		const second = deferred<AvatarSaveResult>();
		vi.mocked(storeAvatar.save)
			.mockReturnValueOnce(first.promise)
			.mockReturnValueOnce(second.promise);
		const { container } = render(AvatarSection, { props: { activeSlot: "head_top" } });
		flushSync();

		await fireEvent.click(tile(container, "uni:hat_cap"));
		await fireEvent.click(tile(container, "uni:hat_float"));
		first.resolve({ ok: false, code: "network" });
		await settle();
		expect(screen.queryByRole("alert")).toBeNull();

		second.resolve({ ok: true });
		await settle();
		await vi.waitFor(() =>
			expect(tile(container, "uni:hat_float")).toHaveAttribute("data-equipped", "true")
		);
		expect(screen.queryByRole("alert")).toBeNull();
		expect(savedCalls()[1].slots.head_top?.item).toBe("uni:hat_float");
	});

	it("goes back to the last saved look when two quick saves both fail", async () => {
		shopMock.owned = new Set([...STARTERS, "uni:hat_cap", "uni:mask_bandit"]);
		const first = deferred<AvatarSaveResult>();
		const second = deferred<AvatarSaveResult>();
		vi.mocked(storeAvatar.save)
			.mockReturnValueOnce(first.promise)
			.mockReturnValueOnce(second.promise)
			.mockResolvedValue({ ok: true });
		const { container } = render(AvatarSection, { props: { activeSlot: "head_top" } });
		flushSync();

		await fireEvent.click(tile(container, "uni:hat_cap"));
		await fireEvent.click(screen.getByRole("tab", { name: "Mask" }));
		await fireEvent.click(tile(container, "uni:mask_bandit"));
		first.resolve({ ok: false, code: "network" });
		second.resolve({ ok: false, code: "network" });

		await vi.waitFor(() =>
			expect(screen.getByRole("alert")).toHaveTextContent("Could not save your look.")
		);
		expect(tile(container, "uni:mask_bandit")).toHaveAttribute("data-equipped", "false");
		await fireEvent.click(screen.getByRole("tab", { name: "Hat" }));
		expect(tile(container, "uni:hat_cap")).toHaveAttribute("data-equipped", "false");

		await fireEvent.click(screen.getByRole("tab", { name: "Mask" }));
		await fireEvent.click(tile(container, "uni:mask_bandit"));
		await vi.waitFor(() => expect(storeAvatar.save).toHaveBeenCalledTimes(3));
		expect(savedCalls()[2].slots.mask?.item).toBe("uni:mask_bandit");
		expect(savedCalls()[2].slots.head_top).toBeUndefined();
		await vi.waitFor(() => expect(screen.queryByRole("alert")).toBeNull());
	});

	it("tries on an unowned tile without saving and offers Buy", async () => {
		const { container } = render(AvatarSection, { props: { activeSlot: "eyes" } });
		flushSync();

		await fireEvent.click(tile(container, "uni:eyes_wide"));
		flushSync();

		expect(storeAvatar.save).not.toHaveBeenCalled();
		expect(tile(container, "uni:eyes_wide")).toHaveAttribute("aria-pressed", "true");
		const buy = screen.getByRole("button", { name: /buy/i });
		expect(buy).toHaveTextContent("50");
		expect(buy.querySelector(".blank-icon, svg, img")).not.toBeNull();

		await fireEvent.click(buy);
		expect(screen.getByRole("dialog")).toBeInTheDocument();
	});

	it("saves the bought part after a successful purchase", async () => {
		shopMock.buy.mockImplementation(async (id: string) => {
			shopMock.owned = new Set([...shopMock.owned, id]);
			return { ok: true, balance: 1450 };
		});
		const { container } = render(AvatarSection, { props: { activeSlot: "eyes" } });
		flushSync();

		await fireEvent.click(tile(container, "uni:eyes_wide"));
		await fireEvent.click(screen.getByRole("button", { name: /buy/i }));
		await fireEvent.click(
			within(screen.getByRole("dialog")).getByRole("button", { name: /confirm/i })
		);

		await vi.waitFor(() => expect(storeAvatar.save).toHaveBeenCalledTimes(1));
		expect(shopMock.buy).toHaveBeenCalledWith("uni:eyes_wide", expect.any(Number));
		expect(savedCalls()[0].slots.eyes?.item).toBe("uni:eyes_wide");
		expect(screen.queryByRole("dialog")).toBeNull();
	});

	it("never saves a try-on in another slot with an owned equip", async () => {
		shopMock.owned = new Set([...STARTERS, "uni:hat_cap"]);
		const { container } = render(AvatarSection, { props: { activeSlot: "eyes" } });
		flushSync();

		await fireEvent.click(tile(container, "uni:eyes_wide"));
		await fireEvent.click(screen.getByRole("tab", { name: "Hat" }));
		await fireEvent.click(tile(container, "uni:hat_cap"));

		await vi.waitFor(() => expect(storeAvatar.save).toHaveBeenCalledTimes(1));
		expect(savedCalls()[0].slots.eyes?.item).toBe("uni:eyes_dot");
		expect(savedCalls()[0].slots.head_top?.item).toBe("uni:hat_cap");
	});

	it("discards an unowned try-on on unmount without saving", async () => {
		const { container, unmount } = render(AvatarSection, { props: { activeSlot: "eyes" } });
		flushSync();
		await fireEvent.click(tile(container, "uni:eyes_wide"));

		unmount();

		expect(storeAvatar.save).not.toHaveBeenCalled();
	});

	it("never saves the parts a tried-on set cleared after None in the Set slot", async () => {
		shopMock.owned = new Set([...STARTERS, "uni:hat_cap", "uni:eyes_wide"]);
		storeAvatar.loadout = savedLook({ head_top: { item: "uni:hat_cap", colours: [] } });
		const { container } = render(AvatarSection, { props: { activeSlot: "set" } });
		flushSync();

		await fireEvent.click(tile(container, "uni:set_suit"));
		await fireEvent.click(container.querySelector(".none-tile")!);
		expect(storeAvatar.save).not.toHaveBeenCalled();

		await fireEvent.click(screen.getByRole("tab", { name: "Eyes" }));
		await fireEvent.click(tile(container, "uni:eyes_wide"));

		await vi.waitFor(() => expect(storeAvatar.save).toHaveBeenCalledTimes(1));
		expect(savedCalls()[0].slots.head_top?.item).toBe("uni:hat_cap");
		expect(savedCalls()[0].slots.set).toBeUndefined();
		expect(savedCalls()[0].slots.eyes?.item).toBe("uni:eyes_wide");
	});

	it("does not save again for a tile that is already worn", async () => {
		const { container } = render(AvatarSection, { props: { activeSlot: "eyes" } });
		flushSync();

		await fireEvent.click(tile(container, "uni:eyes_dot"));
		flushSync();

		expect(storeAvatar.save).not.toHaveBeenCalled();
	});

	it("keeps a colour pick on a tried-on part out of any save", async () => {
		const { container } = render(AvatarSection, { props: { activeSlot: "eyes" } });
		flushSync();
		await fireEvent.click(tile(container, "uni:eyes_wide"));

		const colours = screen.getByRole("group", { name: "Colours" });
		await fireEvent.click(colours.querySelector('[data-swatch-id="basic:green"]')!);
		flushSync();

		expect(storeAvatar.save).not.toHaveBeenCalled();
		expect(container.querySelector('[data-swatch-id="basic:green"]')).toHaveAttribute(
			"aria-pressed",
			"true"
		);
	});

	it("disables the tiles of a slot the worn set blocks and says why", async () => {
		shopMock.owned = new Set([...STARTERS, "uni:hat_cap", "uni:set_suit"]);
		storeAvatar.loadout = savedLook({ set: { item: "uni:set_suit", colours: [] } });
		const { container } = render(AvatarSection, { props: { activeSlot: "head_top" } });
		flushSync();

		expect(screen.getByText(/blocked by set/i)).toBeInTheDocument();
		expect(tile(container, "uni:hat_cap")).toBeDisabled();
		expect(container.querySelector(".none-tile")).toBeDisabled();
	});

	it("keeps a colour pick as a draft until Save", async () => {
		const { container } = render(AvatarSection, { props: { activeSlot: "eyes" } });
		flushSync();

		await pickSwatch(container, "basic:green");

		expect(storeAvatar.save).not.toHaveBeenCalled();
		expect(container.querySelector('[data-swatch-id="basic:green"]')).toHaveAttribute(
			"aria-pressed",
			"true"
		);
		expect(screen.getByText("Unsaved colours")).toBeInTheDocument();
		await fireEvent.click(saveButton());

		await vi.waitFor(() => expect(storeAvatar.save).toHaveBeenCalledTimes(1));
		expect(savedCalls()[0].slots.eyes?.colours).toEqual(["basic:green"]);
		await settle();
		expect(screen.queryByText("Unsaved colours")).toBeNull();
		expect(container.querySelector('[data-swatch-id="basic:green"]')).toHaveAttribute(
			"aria-pressed",
			"true"
		);
	});
});

describe("AvatarSection tile icon mode", () => {
	it("starts in Item mode with one tab stop", () => {
		const { container } = render(AvatarSection, { props: { activeSlot: "eyes" } });
		flushSync();

		const group = screen.getByRole("radiogroup", { name: "Tile icons" });
		const item = within(group).getByRole("radio", { name: "Item" });
		const avatar = within(group).getByRole("radio", { name: "Avatar" });

		expect(item).toHaveAttribute("aria-checked", "true");
		expect(avatar).toHaveAttribute("aria-checked", "false");
		expect(item).toHaveAttribute("tabindex", "0");
		expect(avatar).toHaveAttribute("tabindex", "-1");
		expect(stageOf(tile(container, "uni:eyes_wide"))).toHaveAttribute("data-mode", "isolated");
	});

	it("draws the tiles worn by the viewer in Avatar mode", async () => {
		const { container } = render(AvatarSection, { props: { activeSlot: "eyes" } });
		flushSync();

		await fireEvent.click(screen.getByRole("radio", { name: "Avatar" }));
		flushSync();

		expect(stageOf(tile(container, "uni:eyes_wide"))).toHaveAttribute("data-mode", "onme");
		expect(screen.getByRole("radio", { name: "Avatar" })).toHaveAttribute("aria-checked", "true");
		expect(screen.getByRole("radio", { name: "Item" })).toHaveAttribute("tabindex", "-1");
	});

	it("keeps the choice across a slot change", async () => {
		const { container } = render(AvatarSection, { props: { activeSlot: "eyes" } });
		flushSync();
		await fireEvent.click(screen.getByRole("radio", { name: "Avatar" }));
		flushSync();

		await fireEvent.click(screen.getByRole("tab", { name: "Hat" }));
		flushSync();

		expect(stageOf(tile(container, "uni:hat_cap"))).toHaveAttribute("data-mode", "onme");
		expect(screen.getByRole("radio", { name: "Avatar" })).toHaveAttribute("aria-checked", "true");
	});

	it("keeps the choice across a section remount", async () => {
		const first = render(AvatarSection, { props: { activeSlot: "eyes" } });
		flushSync();
		await fireEvent.click(screen.getByRole("radio", { name: "Avatar" }));
		flushSync();
		first.unmount();

		const second = render(AvatarSection, { props: { activeSlot: "eyes" } });
		flushSync();
		expect(stageOf(tile(second.container, "uni:eyes_wide"))).toHaveAttribute("data-mode", "onme");
	});

	it("moves between the radios with the arrow keys and picks as it moves", async () => {
		render(AvatarSection, { props: { activeSlot: "eyes" } });
		flushSync();

		const item = screen.getByRole("radio", { name: "Item" });
		item.focus();
		await fireEvent.keyDown(item, { key: "ArrowRight" });
		flushSync();

		const avatar = screen.getByRole("radio", { name: "Avatar" });
		expect(avatar).toHaveFocus();
		expect(avatar).toHaveAttribute("aria-checked", "true");
		expect(item).toHaveAttribute("tabindex", "-1");
		expect(storeTileMode.mode).toBe("avatar");

		await fireEvent.keyDown(avatar, { key: "ArrowLeft" });
		flushSync();
		expect(item).toHaveFocus();
		expect(item).toHaveAttribute("aria-checked", "true");
		expect(storeTileMode.mode).toBe("item");
	});

	it("leaves the None tile without an item stage in both modes", async () => {
		const { container } = render(AvatarSection, { props: { activeSlot: "head_top" } });
		flushSync();
		await fireEvent.click(screen.getByRole("radio", { name: "Avatar" }));
		flushSync();

		expect(container.querySelector(".none-tile .item-stage")).toBeNull();
		expect(container.querySelector(".none-tile")).toHaveAttribute("data-equipped", "true");
	});
});

describe("AvatarSection colour draft", () => {
	it("hides Save and Revert while nothing is changed", () => {
		render(AvatarSection, { props: { activeSlot: "eyes" } });
		flushSync();

		expect(screen.queryByRole("button", { name: "Save colours" })).toBeNull();
		expect(screen.queryByRole("button", { name: "Revert" })).toBeNull();
		expect(screen.queryByText("Unsaved colours")).toBeNull();
	});

	it("shows the drafted colour on the stage before any save", async () => {
		const { container } = render(AvatarSection, { props: { activeSlot: "shape" } });
		flushSync();

		await pickSwatch(container, "basic:green");

		const skins = bakeSet.mock.calls.map(([look]) => (look as Loadout | null)?.skin);
		expect(skins).toContain("basic:green");
		expect(storeAvatar.save).not.toHaveBeenCalled();
	});

	it("reverts to the last saved colours", async () => {
		const { container } = render(AvatarSection, { props: { activeSlot: "eyes" } });
		flushSync();
		await pickSwatch(container, "basic:green");

		await fireEvent.click(screen.getByRole("button", { name: "Revert" }));
		flushSync();

		expect(storeAvatar.save).not.toHaveBeenCalled();
		expect(container.querySelector('[data-swatch-id="basic:red"]')).toHaveAttribute(
			"aria-pressed",
			"true"
		);
		expect(screen.queryByText("Unsaved colours")).toBeNull();
	});

	it("drafts the worn item's default colours with Reset", async () => {
		storeAvatar.loadout = savedLook({ eyes: { item: "uni:eyes_dot", colours: ["basic:green"] } });
		const { container } = render(AvatarSection, { props: { activeSlot: "eyes" } });
		flushSync();

		await fireEvent.click(screen.getByRole("button", { name: "Reset to default" }));
		flushSync();
		expect(storeAvatar.save).not.toHaveBeenCalled();
		expect(container.querySelector('[data-swatch-id="basic:red"]')).toHaveAttribute(
			"aria-pressed",
			"true"
		);
		expect(screen.queryByRole("button", { name: "Reset to default" })).toBeNull();

		await fireEvent.click(saveButton());
		await vi.waitFor(() => expect(storeAvatar.save).toHaveBeenCalledTimes(1));
		expect(savedCalls()[0].slots.eyes?.colours).toEqual(["basic:red"]);
	});

	it("offers no Reset for the skin, which has no default", () => {
		render(AvatarSection, { props: { activeSlot: "shape" } });
		flushSync();

		expect(screen.queryByRole("button", { name: "Reset to default" })).toBeNull();
	});

	it("keeps the draft across slots and on the slot list", async () => {
		const { container } = render(AvatarSection, { props: { activeSlot: "eyes" } });
		flushSync();
		await pickSwatch(container, "basic:green");

		await fireEvent.click(screen.getByRole("tab", { name: "Mouth" }));
		flushSync();
		expect(screen.getByText("Unsaved colours")).toBeInTheDocument();
		await fireEvent.click(screen.getByRole("button", { name: /all parts/i }));
		flushSync();
		expect(screen.getByText("Unsaved colours")).toBeInTheDocument();

		await fireEvent.click(saveButton());
		await vi.waitFor(() => expect(storeAvatar.save).toHaveBeenCalledTimes(1));
		expect(savedCalls()[0].slots.eyes?.colours).toEqual(["basic:green"]);
	});

	it("never saves drafted colours with an item equip", async () => {
		shopMock.owned = new Set([...STARTERS, "uni:hat_cap"]);
		const { container } = render(AvatarSection, { props: { activeSlot: "eyes" } });
		flushSync();
		await pickSwatch(container, "basic:green");

		await fireEvent.click(screen.getByRole("tab", { name: "Hat" }));
		await fireEvent.click(tile(container, "uni:hat_cap"));

		await vi.waitFor(() => expect(storeAvatar.save).toHaveBeenCalledTimes(1));
		expect(savedCalls()[0].slots.head_top?.item).toBe("uni:hat_cap");
		expect(savedCalls()[0].slots.eyes?.colours).toEqual(["basic:red"]);
		await settle();
		expect(screen.getByText("Unsaved colours")).toBeInTheDocument();
	});

	it("keeps the draft and says so when the save fails", async () => {
		vi.mocked(storeAvatar.save).mockResolvedValue({ ok: false, code: "network" });
		const { container } = render(AvatarSection, { props: { activeSlot: "eyes" } });
		flushSync();
		await pickSwatch(container, "basic:green");

		await fireEvent.click(saveButton());
		await settle();

		expect(screen.getByText("Unsaved colours")).toBeInTheDocument();
		expect(screen.getByText("Could not save your colours.")).toBeInTheDocument();
		expect(container.querySelector('[data-swatch-id="basic:green"]')).toHaveAttribute(
			"aria-pressed",
			"true"
		);
	});

	it("shows Saving while the save is in flight", async () => {
		const pending = deferred<AvatarSaveResult>();
		vi.mocked(storeAvatar.save).mockReturnValue(pending.promise);
		const { container } = render(AvatarSection, { props: { activeSlot: "eyes" } });
		flushSync();
		await pickSwatch(container, "basic:green");

		await fireEvent.click(saveButton());
		flushSync();
		expect(screen.getByRole("button", { name: "Saving…" })).toBeDisabled();

		pending.resolve({ ok: true });
		await settle();
		expect(screen.queryByRole("button", { name: "Saving…" })).toBeNull();
	});

	it("keeps a pick made while a save is in flight", async () => {
		const pending = deferred<AvatarSaveResult>();
		vi.mocked(storeAvatar.save).mockReturnValueOnce(pending.promise);
		storeAvatar.loadout = savedLook({
			motif: { item: "uni:motif_patches", colours: ["basic:red", "basic:red"] }
		});
		shopMock.owned = new Set([...STARTERS, "uni:motif_patches"]);
		const { container } = render(AvatarSection, { props: { activeSlot: "shape" } });
		flushSync();
		await pickSwatch(container, "basic:green");
		await fireEvent.click(saveButton());
		await fireEvent.click(screen.getByRole("tab", { name: "Eyes" }));
		await pickSwatch(container, "basic:green");

		pending.resolve({ ok: true });
		await settle();

		expect(screen.getByText("Unsaved colours")).toBeInTheDocument();
	});
});

describe("AvatarSection leaving with unsaved colours", () => {
	function dialog(): HTMLElement {
		return screen.getByRole("dialog", { name: "Unsaved colours" });
	}

	it("lets every navigation through while nothing is unsaved", () => {
		render(AvatarSection, { props: { activeSlot: "eyes" } });
		flushSync();

		expect(leaveGuard()("main")).toBe(true);
		expect(screen.queryByRole("dialog")).toBeNull();
	});

	it("asks before leaving, and Discard drops the draft and leaves", async () => {
		const { container } = render(AvatarSection, { props: { activeSlot: "eyes" } });
		flushSync();
		await pickSwatch(container, "basic:green");

		expect(leaveGuard()("main")).toBe(false);
		flushSync();
		await fireEvent.click(within(dialog()).getByRole("button", { name: "Discard" }));
		flushSync();

		expect(storeAvatar.save).not.toHaveBeenCalled();
		expect(storeNavigation.goto).toHaveBeenCalledWith("main");
		expect(screen.queryByText("Unsaved colours")).toBeNull();
	});

	it("saves and then leaves from the dialog", async () => {
		const { container } = render(AvatarSection, { props: { activeSlot: "eyes" } });
		flushSync();
		await pickSwatch(container, "basic:green");

		leaveGuard()("shop");
		flushSync();
		await fireEvent.click(within(dialog()).getByRole("button", { name: "Save colours" }));

		await vi.waitFor(() => expect(storeNavigation.goto).toHaveBeenCalledWith("shop"));
		expect(savedCalls()[0].slots.eyes?.colours).toEqual(["basic:green"]);
	});

	it("stays when the save from the dialog fails", async () => {
		vi.mocked(storeAvatar.save).mockResolvedValue({ ok: false, code: "network" });
		const { container } = render(AvatarSection, { props: { activeSlot: "eyes" } });
		flushSync();
		await pickSwatch(container, "basic:green");

		leaveGuard()("shop");
		flushSync();
		await fireEvent.click(within(dialog()).getByRole("button", { name: "Save colours" }));
		await settle();

		expect(storeNavigation.goto).not.toHaveBeenCalled();
		expect(screen.getByText("Could not save your colours.")).toBeInTheDocument();
	});

	it("keeps editing without a save or a move", async () => {
		const { container } = render(AvatarSection, { props: { activeSlot: "eyes" } });
		flushSync();
		await pickSwatch(container, "basic:green");

		leaveGuard()("main");
		flushSync();
		await fireEvent.click(within(dialog()).getByRole("button", { name: "Keep editing" }));
		flushSync();

		expect(screen.queryByRole("dialog")).toBeNull();
		expect(storeNavigation.goto).not.toHaveBeenCalled();
		expect(screen.getByText("Unsaved colours")).toBeInTheDocument();
	});

	it("never holds back a match start", async () => {
		const { container } = render(AvatarSection, { props: { activeSlot: "eyes" } });
		flushSync();
		await pickSwatch(container, "basic:green");

		expect(leaveGuard()("game")).toBe(true);
	});

	it("asks through requestLeave, and runs the move after Discard", async () => {
		const proceed = vi.fn();
		const { component, container } = render(AvatarSection, { props: { activeSlot: "eyes" } });
		flushSync();
		expect(component.requestLeave(proceed)).toBe(true);
		await pickSwatch(container, "basic:green");

		expect(component.requestLeave(proceed)).toBe(false);
		flushSync();
		await fireEvent.click(within(dialog()).getByRole("button", { name: "Discard" }));

		expect(proceed).toHaveBeenCalledTimes(1);
	});

	it("removes its leave guard on unmount", () => {
		const { unmount } = render(AvatarSection, { props: { activeSlot: "eyes" } });
		flushSync();
		unmount();

		expect(storeNavigation.setLeaveGuard).toHaveBeenLastCalledWith(null);
	});
});

describe("AvatarSection locked colours", () => {
	function swatch(container: HTMLElement, id: string): HTMLElement {
		const found = container.querySelector<HTMLElement>(`[data-swatch-id="${id}"]`);
		if (!found) throw new Error(`no swatch ${id}`);
		return found;
	}

	async function tryLocked(container: HTMLElement, id = "uni:neon:hot"): Promise<void> {
		await fireEvent.click(container.querySelector('[data-palette-id="uni:neon"]')!);
		await fireEvent.click(swatch(container, id));
		flushSync();
	}

	function bakedSkins(): string[] {
		return bakeSet.mock.calls.map(([loadout]) => (loadout as Loadout | null)?.skin ?? "");
	}

	function buyNeonOnConfirm(): void {
		shopMock.buy.mockImplementation(async (id: string) => {
			shopMock.owned = new Set([...shopMock.owned, id]);
			return { ok: true, balance: 1250 };
		});
	}

	async function confirmDialog(): Promise<void> {
		await fireEvent.click(
			within(screen.getByRole("dialog")).getByRole("button", { name: /confirm/i })
		);
	}

	it("tries a locked skin on the stage without saving or leaving", async () => {
		const { container } = render(AvatarSection, { props: { activeSlot: "shape" } });
		flushSync();

		await tryLocked(container);

		expect(storeAvatar.save).not.toHaveBeenCalled();
		expect(storeNavigation.goto).not.toHaveBeenCalled();
		expect(bakedSkins()).toContain("uni:neon:hot");
		expect(swatch(container, "uni:neon:hot")).toHaveAttribute("aria-pressed", "true");
		expect(screen.getByText("Trying this colour")).toBeInTheDocument();
	});

	it("offers Buy palette at the palette's price and opens its purchase", async () => {
		const { container } = render(AvatarSection, { props: { activeSlot: "shape" } });
		flushSync();

		await tryLocked(container);
		const buy = screen.getByRole("button", { name: /buy palette/i });
		expect(buy).toHaveTextContent("250");
		expect(buy.querySelector(".blank-icon, svg, img")).not.toBeNull();

		await fireEvent.click(buy);
		expect(within(screen.getByRole("dialog")).getByText("Neon")).toBeInTheDocument();
	});

	it("buys the palette and then saves the tried colour", async () => {
		buyNeonOnConfirm();
		const { container } = render(AvatarSection, { props: { activeSlot: "shape" } });
		flushSync();

		await tryLocked(container);
		await fireEvent.click(screen.getByRole("button", { name: /buy palette/i }));
		await confirmDialog();

		await vi.waitFor(() => expect(storeAvatar.save).toHaveBeenCalledTimes(1));
		expect(shopMock.buy).toHaveBeenCalledWith("uni:neon", expect.any(Number));
		expect(savedCalls()[0].skin).toBe("uni:neon:hot");
		expect(screen.queryByRole("dialog")).toBeNull();
		expect(screen.queryByRole("button", { name: /buy palette/i })).toBeNull();
		expect(swatch(container, "uni:neon:hot")).toHaveAttribute("data-locked", "false");
	});

	it("saves a bought colour on a part's region", async () => {
		buyNeonOnConfirm();
		const { container } = render(AvatarSection, { props: { activeSlot: "eyes" } });
		flushSync();

		await tryLocked(container, "uni:neon:volt");
		expect(storeAvatar.save).not.toHaveBeenCalled();
		await fireEvent.click(screen.getByRole("button", { name: /buy palette/i }));
		await confirmDialog();

		await vi.waitFor(() => expect(storeAvatar.save).toHaveBeenCalledTimes(1));
		expect(savedCalls()[0].slots.eyes?.colours).toEqual(["uni:neon:volt"]);
	});

	it("keeps the tried colour when the purchase is cancelled", async () => {
		const { container } = render(AvatarSection, { props: { activeSlot: "shape" } });
		flushSync();

		await tryLocked(container);
		await fireEvent.click(screen.getByRole("button", { name: /buy palette/i }));
		await fireEvent.click(
			within(screen.getByRole("dialog")).getByRole("button", { name: /cancel/i })
		);
		flushSync();

		expect(screen.queryByRole("dialog")).toBeNull();
		expect(swatch(container, "uni:neon:hot")).toHaveAttribute("aria-pressed", "true");
		expect(screen.getByRole("button", { name: /buy palette/i })).toBeInTheDocument();
		expect(storeAvatar.save).not.toHaveBeenCalled();
	});

	it("drops the tried colour when an owned swatch is picked", async () => {
		const { container } = render(AvatarSection, { props: { activeSlot: "shape" } });
		flushSync();

		await tryLocked(container);
		await fireEvent.click(container.querySelector('[data-palette-id="basic"]')!);
		await fireEvent.click(swatch(container, "basic:green"));
		await fireEvent.click(saveButton());

		await vi.waitFor(() => expect(storeAvatar.save).toHaveBeenCalledTimes(1));
		expect(savedCalls()[0].skin).toBe("basic:green");
		expect(screen.queryByRole("button", { name: /buy palette/i })).toBeNull();
		expect(screen.queryByText("Trying this colour")).toBeNull();
	});

	it("keeps the tried colour when an owned swatch is picked in another region", async () => {
		shopMock.owned = new Set([...STARTERS, "uni:motif_patches"]);
		storeAvatar.loadout = savedLook({
			motif: { item: "uni:motif_patches", colours: ["basic:red", "basic:red"] }
		});
		const { container } = render(AvatarSection, { props: { activeSlot: "motif" } });
		flushSync();

		await tryLocked(container);
		await fireEvent.click(container.querySelector('.colour-region[data-region="1"]')!);
		await fireEvent.click(container.querySelector('[data-palette-id="basic"]')!);
		await fireEvent.click(swatch(container, "basic:green"));
		await fireEvent.click(saveButton());

		await vi.waitFor(() => expect(storeAvatar.save).toHaveBeenCalledTimes(1));
		expect(savedCalls()[0].slots.motif?.colours).toEqual(["basic:red", "basic:green"]);
		expect(screen.getByText("Trying this colour")).toBeInTheDocument();
		expect(screen.getByRole("button", { name: /buy palette/i })).toBeInTheDocument();
	});

	it("never saves the tried colour with an unrelated owned equip", async () => {
		shopMock.owned = new Set([...STARTERS, "uni:hat_cap"]);
		const { container } = render(AvatarSection, { props: { activeSlot: "eyes" } });
		flushSync();

		await tryLocked(container);
		await fireEvent.click(screen.getByRole("tab", { name: "Hat" }));
		await fireEvent.click(tile(container, "uni:hat_cap"));

		await vi.waitFor(() => expect(storeAvatar.save).toHaveBeenCalledTimes(1));
		expect(savedCalls()[0].slots.head_top?.item).toBe("uni:hat_cap");
		expect(savedCalls()[0].slots.eyes?.colours).toEqual(["basic:red"]);
		expect(JSON.stringify(savedCalls()[0])).not.toContain("uni:neon");
	});

	it("never bakes the tried colour into a tried-on part that is then bought", async () => {
		shopMock.buy.mockImplementation(async (id: string) => {
			shopMock.owned = new Set([...shopMock.owned, id]);
			return { ok: true, balance: 1450 };
		});
		const { container } = render(AvatarSection, { props: { activeSlot: "shape" } });
		flushSync();

		await tryLocked(container);
		await fireEvent.click(screen.getByRole("tab", { name: "Eyes" }));
		await fireEvent.click(tile(container, "uni:eyes_wide"));
		await fireEvent.click(screen.getByRole("button", { name: /^buy/i }));
		await confirmDialog();

		await vi.waitFor(() => expect(storeAvatar.save).toHaveBeenCalledTimes(1));
		expect(savedCalls()[0].slots.eyes?.item).toBe("uni:eyes_wide");
		expect(JSON.stringify(savedCalls()[0])).not.toContain("uni:neon");
	});

	it("keeps the colour a try-on when the buy succeeds but the palette is not owned", async () => {
		shopMock.buy.mockResolvedValue({ ok: true, balance: 1250 });
		const { container } = render(AvatarSection, { props: { activeSlot: "shape" } });
		flushSync();

		await tryLocked(container);
		await fireEvent.click(screen.getByRole("button", { name: /buy palette/i }));
		await confirmDialog();

		await vi.waitFor(() => expect(shopMock.fetchMine).toHaveBeenCalled());
		await settle();
		expect(screen.queryByRole("dialog")).toBeNull();
		for (const saved of savedCalls()) expect(saved.skin).toBe("basic:red");
		expect(JSON.stringify(savedCalls())).not.toContain("uni:neon");
		expect(screen.getByText("Trying this colour")).toBeInTheDocument();
		expect(screen.getByRole("button", { name: /buy palette/i })).toBeInTheDocument();
		expect(swatch(container, "uni:neon:hot")).toHaveAttribute("data-locked", "true");
	});

	it("saves the colour once the resync shows the palette as owned", async () => {
		shopMock.buy.mockResolvedValue({ ok: true, balance: 1250 });
		const { container } = render(AvatarSection, { props: { activeSlot: "shape" } });
		flushSync();
		shopMock.fetchMine.mockImplementation(async () => {
			shopMock.owned = new Set([...shopMock.owned, "uni:neon"]);
		});

		await tryLocked(container);
		await fireEvent.click(screen.getByRole("button", { name: /buy palette/i }));
		await confirmDialog();

		await vi.waitFor(() => expect(storeAvatar.save).toHaveBeenCalledTimes(1));
		expect(savedCalls()[0].skin).toBe("uni:neon:hot");
	});

	it("never saves the bought colour when the try-on changed during the resync", async () => {
		shopMock.buy.mockResolvedValue({ ok: true, balance: 1250 });
		const resync = deferred<void>();
		const { container } = render(AvatarSection, { props: { activeSlot: "shape" } });
		flushSync();
		shopMock.fetchMine.mockImplementation(async () => {
			await resync.promise;
			shopMock.owned = new Set([...shopMock.owned, "uni:neon"]);
		});

		await tryLocked(container);
		await fireEvent.click(screen.getByRole("button", { name: /buy palette/i }));
		await confirmDialog();
		await vi.waitFor(() => expect(shopMock.fetchMine).toHaveBeenCalled());
		await fireEvent.click(swatch(container, "uni:neon:volt"));
		flushSync();
		resync.resolve();
		await settle();

		expect(JSON.stringify(savedCalls())).not.toContain("uni:neon:hot");
	});

	it("keeps the colour a try-on when the resync fails", async () => {
		shopMock.buy.mockResolvedValue({ ok: true, balance: 1250 });
		const { container } = render(AvatarSection, { props: { activeSlot: "shape" } });
		flushSync();
		shopMock.fetchMine.mockRejectedValue(new Error("offline"));

		await tryLocked(container);
		await fireEvent.click(screen.getByRole("button", { name: /buy palette/i }));
		await confirmDialog();
		await vi.waitFor(() => expect(shopMock.fetchMine).toHaveBeenCalled());
		await settle();

		expect(storeAvatar.save).not.toHaveBeenCalled();
		expect(screen.getByText("Trying this colour")).toBeInTheDocument();
	});

	it("drops the tried colour when its palette becomes owned another way", async () => {
		shopMock.buy.mockImplementation(async (id: string) => {
			shopMock.owned = new Set([...shopMock.owned, id, "uni:neon"]);
			return { ok: true, balance: 1450 };
		});
		const { container } = render(AvatarSection, { props: { activeSlot: "shape" } });
		flushSync();

		await tryLocked(container);
		await fireEvent.click(screen.getByRole("tab", { name: "Eyes" }));
		await fireEvent.click(tile(container, "uni:eyes_wide"));
		await fireEvent.click(screen.getByRole("button", { name: /^buy/i }));
		await confirmDialog();
		await vi.waitFor(() => expect(storeAvatar.save).toHaveBeenCalledTimes(1));
		await fireEvent.click(screen.getByRole("tab", { name: "Shape" }));
		await fireEvent.click(container.querySelector('[data-palette-id="uni:neon"]')!);
		flushSync();

		expect(screen.queryByText("Trying this colour")).toBeNull();
		expect(screen.queryByRole("button", { name: /buy palette/i })).toBeNull();
		expect(swatch(container, "uni:neon:hot")).toHaveAttribute("aria-pressed", "false");
	});

	it("never shows a colour try-on for a palette that is not on sale", async () => {
		const catalogue = avatarFixture();
		const neon = catalogue.palettes.find((palette) => palette.id === "uni:neon");
		if (neon) neon.price = 0;
		setCatalogueForTest(catalogue);
		const { container } = render(AvatarSection, { props: { activeSlot: "shape" } });
		flushSync();

		await tryLocked(container);

		expect(screen.queryByText("Trying this colour")).toBeNull();
		expect(screen.queryByRole("button", { name: /buy palette/i })).toBeNull();
		expect(bakedSkins()).not.toContain("uni:neon:hot");
		expect(storeAvatar.save).not.toHaveBeenCalled();
	});

	it("offers no try-on on a locked swatch whose palette is not on sale", async () => {
		const catalogue = avatarFixture();
		const neon = catalogue.palettes.find((palette) => palette.id === "uni:neon");
		if (neon) neon.price = 0;
		setCatalogueForTest(catalogue);
		const { container } = render(AvatarSection, { props: { activeSlot: "shape" } });
		flushSync();
		await fireEvent.click(container.querySelector('[data-palette-id="uni:neon"]')!);

		const locked = swatch(container, "uni:neon:hot");
		expect(locked).toHaveAttribute("data-locked", "true");
		expect(locked).toHaveAttribute("aria-disabled", "true");
		expect(locked.getAttribute("aria-label")).not.toMatch(/try/i);
		expect(locked.getAttribute("title")).not.toMatch(/try/i);
	});

	it("names the palette instead of the part in the palette bar", async () => {
		const { container } = render(AvatarSection, { props: { activeSlot: "eyes" } });
		flushSync();

		await tryLocked(container, "uni:neon:volt");

		const bar = container.querySelector<HTMLElement>(".slot-action");
		if (!bar) throw new Error("no action bar");
		expect(bar.querySelector(".action-name")).toHaveTextContent("Neon");
		expect(bar).not.toHaveTextContent("Dot");
		expect(bar.querySelectorAll(".action-rarity")).toHaveLength(1);
	});

	it("discards the tried colour on unmount without saving", async () => {
		const { container, unmount } = render(AvatarSection, { props: { activeSlot: "shape" } });
		flushSync();
		await tryLocked(container);

		unmount();

		expect(storeAvatar.save).not.toHaveBeenCalled();
	});
});

describe("AvatarSection focus and semantics", () => {
	it("moves focus to the open slot's tab, and back to its row on All parts", async () => {
		const { container } = render(AvatarSection);
		flushSync();

		row(container, "eyes").focus();
		await fireEvent.click(row(container, "eyes"));
		await vi.waitFor(() =>
			expect(document.activeElement).toBe(screen.getByRole("tab", { name: "Eyes" }))
		);

		await fireEvent.click(screen.getByRole("button", { name: /all parts/i }));
		await vi.waitFor(() => expect(document.activeElement).toBe(row(container, "eyes")));
	});

	it("keeps focus in the section when the parent changes the active slot", async () => {
		const { container, rerender } = render(AvatarSection, { props: { activeSlot: "mask" } });
		flushSync();
		expect(document.activeElement).toBe(document.body);

		await rerender({ activeSlot: null });
		await vi.waitFor(() => expect(document.activeElement).toBe(row(container, "mask")));

		await rerender({ activeSlot: "mouth" });
		await vi.waitFor(() =>
			expect(document.activeElement).toBe(screen.getByRole("tab", { name: "Mouth" }))
		);
	});

	it("labels the slot content as the panel of the selected tab", () => {
		render(AvatarSection, { props: { activeSlot: "eyes" } });
		flushSync();

		const tab = screen.getByRole("tab", { name: "Eyes" });
		const panel = screen.getByRole("tabpanel", { name: "Eyes" });
		expect(tab).toHaveAttribute("aria-controls", panel.id);
		expect(within(panel).getByRole("heading", { name: "Owned" })).toBeInTheDocument();
	});

	it("fetches ownership only while the shop store has not loaded it", () => {
		render(AvatarSection);
		flushSync();
		expect(shopMock.fetchMine).toHaveBeenCalledTimes(1);
		cleanup();

		shopMock.fetchMine.mockClear();
		(shopMock as { status?: string }).status = "ready";
		render(AvatarSection);
		flushSync();
		expect(shopMock.fetchMine).not.toHaveBeenCalled();
	});

	it("never puts a locked secret's real id in the page", () => {
		const catalogue = avatarFixture();
		const wide = catalogue.items.find((entry) => entry.id === "uni:eyes_wide");
		if (wide) wide.secret = { hint: "Win ten games" };
		setCatalogueForTest(catalogue);
		const { container } = render(AvatarSection, { props: { activeSlot: "eyes" } });
		flushSync();

		expect(container.innerHTML).not.toContain("uni:eyes_wide");
		expect(container.querySelector('[data-item-id="secret:2"]')).not.toBeNull();
	});
});

describe("AvatarSection guest", () => {
	it("shows the register prompt and no slots or stage", () => {
		storeAuth.isGuest = true;
		const { container } = render(AvatarSection);
		flushSync();

		expect(screen.getByText(/register to customise/i)).toBeInTheDocument();
		expect(container.querySelector(".slot-row")).toBeNull();
		expect(container.querySelector(".avatar-stage")).toBeNull();
	});
});

describe("AvatarSection colour block styles", () => {
	function rule(source: string, selector: string): string {
		const escaped = selector.replace(/[.*+?^${}()|[\]\\]/g, "\\$&");
		return source.match(new RegExp(`${escaped}\\s*\\{[^}]*\\}`))?.[0] ?? "";
	}

	it("fits the rarity pill to its label inside the pixel-bordered inset", () => {
		const pill = rule(sectionSource, ".action-rarity");
		expect(pill).toMatch(/display:\s*inline-flex/);
		expect(pill).toMatch(/align-items:\s*center/);
		expect(pill).toMatch(/line-height:\s*1;/);
		expect(pill).toMatch(/padding:\s*calc\([^;]*var\(--pc-width, 2px\)\)/);
		expect(pill).toMatch(/white-space:\s*nowrap/);
	});

	it("gives every palette card one width and a label that is not clipped", () => {
		expect(rule(pickerSource, ".palette-tile")).toMatch(/min-width:\s*6\.5rem/);
		expect(rule(pickerSource, ".palette-tile")).toMatch(/min-height:\s*4\.25rem/);
		const name = rule(pickerSource, ".palette-tile-name");
		expect(name).toMatch(/text-overflow:\s*ellipsis/);
		expect(name).toMatch(/line-height:\s*1\.4/);
	});

	it("keeps the swatch grid in its own bounded strip", () => {
		const strip = rule(colourRowSource, ".colour-swatches");
		expect(strip).toMatch(/max-height:\s*6\.5rem/);
		expect(strip).toMatch(/overflow-y:\s*auto/);
		expect(strip).toMatch(/overflow-x:\s*hidden/);
	});

	it("gives every swatch a 44px target around a smaller colour cell", () => {
		const swatch = rule(colourRowSource, ".colour-swatch");
		expect(swatch).toMatch(/width:\s*44px/);
		expect(swatch).toMatch(/height:\s*44px/);
		expect(rule(colourRowSource, ".colour-swatch::before")).toMatch(/inset:\s*7px/);
	});
});
