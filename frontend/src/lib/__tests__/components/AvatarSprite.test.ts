import { describe, it, expect } from "vitest";
import { render, screen } from "@testing-library/svelte";
import AvatarSprite, { bobDelayMs } from "$components/common/AvatarSprite.svelte";
import { FRAME_COUNT, FRAME_MS } from "$lib/avatar/types";

const LOOP_MS = FRAME_COUNT * FRAME_MS;
const STRIP_URL = "blob:http://localhost/avatar-strip";

function spriteParts(container: HTMLElement): { box: HTMLElement; strip: HTMLElement } {
	return {
		box: container.querySelector(".avatar-sprite") as HTMLElement,
		strip: container.querySelector(".avatar-sprite-strip") as HTMLElement
	};
}

describe("AvatarSprite", () => {
	it("keeps a one-frame box and sizes the sheet inside it", () => {
		const { container } = render(AvatarSprite, { props: { url: STRIP_URL, size: 96 } });
		const { box, strip } = spriteParts(container);

		expect(box.style.width).toBe("96px");
		expect(box.style.height).toBe("96px");
		expect(box.style.getPropertyValue("--avatar-frames")).toBe(String(FRAME_COUNT));
		expect(strip.style.getPropertyValue("background-image")).toContain(STRIP_URL);
	});

	it("size 32 keeps the frame box at 32px", () => {
		const { container } = render(AvatarSprite, { props: { url: STRIP_URL, size: 32 } });
		const { box } = spriteParts(container);

		expect(box.style.width).toBe("32px");
		expect(box.style.height).toBe("32px");
	});

	it("the animation uses steps(5) and a 600ms duration", () => {
		const { container } = render(AvatarSprite, { props: { url: STRIP_URL, size: 32 } });
		const { strip } = spriteParts(container);
		const animation = strip.style.getPropertyValue("animation");

		expect(animation).toContain("steps(5)");
		expect(animation).toContain("600ms");
	});

	it("bobDelayMs is the same for the same clock reading and negative", () => {
		expect(bobDelayMs(1234)).toBe(bobDelayMs(1234));
		expect(bobDelayMs(1234)).toBeLessThan(0);
	});

	it("bobDelayMs wraps at the loop length", () => {
		expect(bobDelayMs(100)).toBe(bobDelayMs(100 + LOOP_MS));
		expect(bobDelayMs(100)).toBe(-100);
	});

	it("has an accessible name only when a label is given", () => {
		const { unmount } = render(AvatarSprite, {
			props: { url: STRIP_URL, size: 32, label: "Ada" }
		});
		expect(screen.getByRole("img", { name: "Ada" })).toBeTruthy();
		unmount();

		const { container } = render(AvatarSprite, { props: { url: STRIP_URL, size: 32 } });
		const { box } = spriteParts(container);

		expect(box.getAttribute("aria-hidden")).toBe("true");
		expect(screen.queryByRole("img")).toBeNull();
	});
});
