import { describe, expect, it } from "vitest";
import { getCatalogue } from "$lib/avatar/catalogue";
import en from "../../../../messages/en.json";

const messages = en as Record<string, string>;

function messageSuffix(id: string): string {
	return id.replaceAll(":", "_");
}

describe("shop item names", () => {
	for (const item of getCatalogue().items) {
		it(`${item.id} has an English name message`, () => {
			expect(messages).toHaveProperty(`shop_item_${messageSuffix(item.id)}`);
		});
	}

	for (const palette of getCatalogue().palettes) {
		it(`palette ${palette.id} has an English name message`, () => {
			expect(messages).toHaveProperty(`shop_palette_${messageSuffix(palette.id)}`);
		});
	}
});
