/**
 * @file markdown.ts
 * @brief The Workshop description reader. It turns a markdown subset into a
 * small node tree. It never builds HTML: a screen draws the nodes with
 * escaped text, so a bundle cannot inject an element or an attribute.
 *
 * Allowed: paragraphs, `##` and `###` headings, bold, italic, inline code,
 * code blocks, bullet and numbered lists, links. Raw HTML, images and every
 * other syntax stay plain text.
 */

/** The longest source read; the server also caps the description. */
export const MAX_MARKDOWN_CHARS = 8000;

/** Inline node of one text run. */
export type InlineNode =
	| { kind: "text"; text: string }
	| { kind: "bold"; text: string }
	| { kind: "italic"; text: string }
	| { kind: "code"; text: string }
	| { kind: "link"; text: string; href: string; target: "internal" | "external" };

/** Block node of one description. */
export type BlockNode =
	| { kind: "heading"; level: 2 | 3; inline: InlineNode[] }
	| { kind: "paragraph"; inline: InlineNode[] }
	| { kind: "list"; ordered: boolean; items: InlineNode[][] }
	| { kind: "code"; text: string };

/** How a link may be used. `blocked` never gets an `href`. */
export type LinkClass = "internal" | "external" | "blocked";

const SITE_HOSTS = new Set(["playuni.app", "www.playuni.app"]);

/**
 * Sorts a link target. Only absolute http(s) URLs pass; every other scheme,
 * a protocol-relative URL and a bare path are blocked.
 */
export function classifyLink(raw: string): LinkClass {
	const value = raw.trim();
	if (!/^https?:\/\//i.test(value)) return "blocked";
	let url: URL;
	try {
		url = new URL(value);
	} catch {
		return "blocked";
	}
	if (url.protocol !== "http:" && url.protocol !== "https:") return "blocked";
	return SITE_HOSTS.has(url.hostname.toLowerCase()) ? "internal" : "external";
}

const INLINE_PATTERN =
	/!\[([^\]]*)\]\(([^)\s]*)\)|\[([^\]]+)\]\(([^)\s]*)\)|`([^`]+)`|\*\*([^*]+)\*\*|\*([^*]+)\*/g;

/** Splits one line of text into inline nodes. */
function parseInline(text: string): InlineNode[] {
	const nodes: InlineNode[] = [];
	let cursor = 0;
	const push = (value: string): void => {
		if (value !== "") nodes.push({ kind: "text", text: value });
	};
	for (const match of text.matchAll(INLINE_PATTERN)) {
		const at = match.index ?? 0;
		push(text.slice(cursor, at));
		cursor = at + match[0].length;
		const [, imageAlt, , linkText, linkHref, code, bold, italic] = match;
		if (imageAlt !== undefined) {
			// INFO: no images in a description; the alt text stays.
			push(imageAlt);
		} else if (linkText !== undefined) {
			const kind = classifyLink(linkHref ?? "");
			if (kind === "blocked") push(linkText);
			else
				nodes.push({ kind: "link", text: linkText, href: (linkHref ?? "").trim(), target: kind });
		} else if (code !== undefined) {
			nodes.push({ kind: "code", text: code });
		} else if (bold !== undefined) {
			nodes.push({ kind: "bold", text: bold });
		} else if (italic !== undefined) {
			nodes.push({ kind: "italic", text: italic });
		}
	}
	push(text.slice(cursor));
	return nodes;
}

const BULLET = /^\s*[-*]\s+(.*)$/;
const NUMBERED = /^\s*\d+[.)]\s+(.*)$/;
const HEADING = /^(#{2,3})\s+(.*)$/;

/** Reads a description into blocks. Input past the cap is dropped. */
export function parseMarkdown(source: string): BlockNode[] {
	const lines = source.slice(0, MAX_MARKDOWN_CHARS).replace(/\r\n?/g, "\n").split("\n");
	const blocks: BlockNode[] = [];
	let paragraph: string[] = [];

	const flush = (): void => {
		if (paragraph.length > 0)
			blocks.push({ kind: "paragraph", inline: parseInline(paragraph.join(" ")) });
		paragraph = [];
	};

	for (let index = 0; index < lines.length; index++) {
		const line = lines[index];
		if (line.trimStart().startsWith("```")) {
			flush();
			const body: string[] = [];
			index++;
			while (index < lines.length && !lines[index].trimStart().startsWith("```")) {
				body.push(lines[index]);
				index++;
			}
			blocks.push({ kind: "code", text: body.join("\n") });
			continue;
		}
		if (line.trim() === "") {
			flush();
			continue;
		}
		const heading = HEADING.exec(line);
		if (heading) {
			flush();
			blocks.push({
				kind: "heading",
				level: heading[1].length === 2 ? 2 : 3,
				inline: parseInline(heading[2])
			});
			continue;
		}
		const bullet = BULLET.exec(line);
		const numbered = bullet ? null : NUMBERED.exec(line);
		const item = bullet ?? numbered;
		if (item) {
			flush();
			const ordered = numbered !== null;
			const last = blocks[blocks.length - 1];
			if (last?.kind === "list" && last.ordered === ordered) last.items.push(parseInline(item[1]));
			else blocks.push({ kind: "list", ordered, items: [parseInline(item[1])] });
			continue;
		}
		paragraph.push(line.trim());
	}
	flush();
	return blocks;
}
