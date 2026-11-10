// The content update notice texts exist in every catalogue, so no locale
// renders a raw key over the running screen.

import { describe, expect, it } from "vitest";
import de from "../../../../messages/de.json";
import en from "../../../../messages/en.json";
import es from "../../../../messages/es.json";
import itLocale from "../../../../messages/it.json";
import ja from "../../../../messages/ja.json";
import ko from "../../../../messages/ko.json";
import pseudo from "../../../../messages/pseudo.json";
import ru from "../../../../messages/ru.json";
import uk from "../../../../messages/uk.json";
import zh from "../../../../messages/zh.json";

const CATALOGUES: Record<string, Record<string, string>> = {
	de,
	en,
	es,
	it: itLocale,
	ja,
	ko,
	pseudo,
	ru,
	uk,
	zh
};

const CONTENT_UPDATE_KEYS = [
	"content_update_available",
	"content_update_refresh",
	"content_update_dismiss"
] as const;

describe("content update message keys", () => {
	for (const [locale, catalogue] of Object.entries(CATALOGUES)) {
		it(`${locale} has every key`, () => {
			for (const key of CONTENT_UPDATE_KEYS) {
				const text = catalogue[key];
				expect(text, `${locale}.json misses "${key}"`).toBeTypeOf("string");
				expect(text!.trim().length, `${locale}.json "${key}" is empty`).toBeGreaterThan(0);
			}
		});
	}

	it("brackets every pseudo text", () => {
		for (const key of CONTENT_UPDATE_KEYS) {
			expect(pseudo[key as keyof typeof pseudo], key).toMatch(/^\[.*\]$/);
		}
	});
});
