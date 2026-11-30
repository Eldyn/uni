// The description renderer is an allowlist: it builds nodes, never HTML, so
// hostile bundle text can only show as plain text.

import { describe, expect, it, vi } from "vitest";
import { fireEvent, render, screen } from "@testing-library/svelte";
import WorkshopMarkdown from "$components/workshop/WorkshopMarkdown.svelte";
import { classifyLink, parseMarkdown } from "$lib/workshop/markdown";

describe("parseMarkdown", () => {
	it("reads headings, paragraphs, lists and code blocks", () => {
		const blocks = parseMarkdown(
			[
				"## Title",
				"",
				"One **bold** and *soft* and `code`.",
				"",
				"- a",
				"- b",
				"",
				"```",
				"x < y",
				"```"
			].join("\n")
		);
		expect(blocks.map((block) => block.kind)).toEqual(["heading", "paragraph", "list", "code"]);
		expect(blocks[3]).toMatchObject({ kind: "code", text: "x < y" });
	});

	it("caps the input, so a huge description cannot stall the page", () => {
		const blocks = parseMarkdown("a".repeat(100_000));
		const text = JSON.stringify(blocks);
		expect(text.length).toBeLessThan(20_000);
	});

	it("keeps a link only for http, https and a bare path of the site", () => {
		expect(classifyLink("https://playuni.app/x")).toBe("internal");
		expect(classifyLink("https://example.com/a")).toBe("external");
		expect(classifyLink("http://example.com")).toBe("external");
		expect(classifyLink("javascript:alert(1)")).toBe("blocked");
		expect(classifyLink("  JaVaScRiPt:alert(1)")).toBe("blocked");
		expect(classifyLink("data:text/html,<b>x</b>")).toBe("blocked");
		expect(classifyLink("vbscript:x")).toBe("blocked");
		expect(classifyLink("//evil.example/x")).toBe("blocked");
		expect(classifyLink("/relative")).toBe("blocked");
	});
});

describe("WorkshopMarkdown", () => {
	it("draws a script tag as text, never as an element", () => {
		const { container } = render(WorkshopMarkdown, {
			source: "Hello <script>alert(1)</script> world"
		});
		expect(container.querySelector("script")).toBeNull();
		expect(container.textContent).toContain("<script>alert(1)</script>");
	});

	it("draws an onerror attribute as text, never as an attribute", () => {
		const { container } = render(WorkshopMarkdown, {
			source: '<img src=x onerror="alert(1)"> and ![x](y" onerror="z)'
		});
		expect(container.querySelector("img")).toBeNull();
		expect(container.querySelector("[onerror]")).toBeNull();
		expect(container.textContent).toContain('onerror="alert(1)"');
	});

	it("never gives a javascript: link an href", () => {
		const { container } = render(WorkshopMarkdown, {
			source: "[click](javascript:alert(1)) and [again](  JAVASCRIPT:alert(2))"
		});
		for (const anchor of Array.from(container.querySelectorAll("a"))) {
			expect(anchor.getAttribute("href") ?? "").not.toMatch(/javascript:/i);
		}
		expect(container.querySelector('[href*="javascript" i]')).toBeNull();
		// INFO: a blocked link keeps its words as plain text.
		expect(container.textContent).toContain("click");
	});

	it("draws no image, only its alt text", () => {
		const { container } = render(WorkshopMarkdown, { source: "![the logo](https://x.test/a.png)" });
		expect(container.querySelector("img")).toBeNull();
		expect(container.textContent).toContain("the logo");
	});

	it("asks before it leaves for an outside link, with the full URL", async () => {
		const { container } = render(WorkshopMarkdown, {
			source: "[docs](https://example.com/very/long/path?a=1)"
		});
		expect(container.querySelector("a")).toBeNull();

		await fireEvent.click(screen.getByRole("button", { name: "docs" }));
		expect(screen.getByText("You are leaving UNI")).toBeInTheDocument();
		expect(screen.getByText("https://example.com/very/long/path?a=1")).toBeInTheDocument();
		const go = screen.getByRole("link", { name: "Open the link" });
		expect(go.getAttribute("href")).toBe("https://example.com/very/long/path?a=1");
		expect(go.getAttribute("rel")).toBe("noopener noreferrer");
		expect(go.getAttribute("target")).toBe("_blank");

		await fireEvent.click(screen.getByRole("button", { name: "Stay here" }));
		expect(screen.queryByText("You are leaving UNI")).not.toBeInTheDocument();
	});

	it("opens a link to the site in place", () => {
		render(WorkshopMarkdown, { source: "[home](https://playuni.app/shop)" });
		const anchor = screen.getByRole("link", { name: "home" });
		expect(anchor.getAttribute("href")).toBe("https://playuni.app/shop");
		expect(anchor.getAttribute("rel")).toBe("noopener noreferrer");
		expect(anchor.getAttribute("target")).toBeNull();
	});

	it("says so when there is no description", () => {
		render(WorkshopMarkdown, { source: "" });
		expect(screen.getByText("The author wrote no description.")).toBeInTheDocument();
	});

	it("does not call fetch or touch the DOM outside its root", () => {
		const spy = vi.spyOn(globalThis, "fetch");
		render(WorkshopMarkdown, { source: "<iframe src=//evil></iframe>" });
		expect(spy).not.toHaveBeenCalled();
		expect(document.querySelector("iframe")).toBeNull();
	});
});
