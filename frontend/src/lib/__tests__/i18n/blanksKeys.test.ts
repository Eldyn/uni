// The Get Blanks sheet texts exist in every catalogue and keep their
// placeholders, so no locale renders a raw "{time}".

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

const BLANKS_KEYS: Record<string, readonly string[]> = {
	shop_blanks_add: [],
	shop_blanks_title: [],
	shop_blanks_close: [],
	shop_blanks_loading: [],
	shop_blanks_empty: [],
	shop_blanks_load_error: [],
	shop_blanks_retry: [],
	shop_blanks_reward: ["amount"],
	shop_blanks_today: ["count", "cap"],
	shop_blanks_ready_in: ["time"],
	shop_blanks_cap_reached: ["time"],
	shop_blanks_provider_ad: [],
	shop_blanks_coming_soon: [],
	shop_blanks_running: [],
	shop_blanks_granted: ["amount"],
	shop_blanks_error_unverified: [],
	shop_blanks_error_disabled: [],
	shop_blanks_error_unknown: [],
	shop_blanks_error_cooldown: [],
	shop_blanks_error_cap: [],
	shop_blanks_error_network: [],
	shop_blanks_error_guest: [],
	shop_blanks_error_no_ad: []
};

describe("Get Blanks message keys", () => {
	for (const [locale, catalogue] of Object.entries(CATALOGUES)) {
		it(`${locale} has every key with its placeholders`, () => {
			for (const [key, placeholders] of Object.entries(BLANKS_KEYS)) {
				const text = catalogue[key];
				expect(text, `${locale}.json misses "${key}"`).toBeTypeOf("string");
				expect(text!.trim().length, `${locale}.json "${key}" is empty`).toBeGreaterThan(0);
				for (const placeholder of placeholders) {
					expect(text, `${locale}.json "${key}" lost {${placeholder}}`).toContain(
						`{${placeholder}}`
					);
				}
			}
		});
	}

	it("brackets every pseudo text", () => {
		for (const key of Object.keys(BLANKS_KEYS)) {
			expect(pseudo[key as keyof typeof pseudo], key).toMatch(/^\[.*\]$/);
		}
	});
});
