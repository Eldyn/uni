import { readFileSync } from "node:fs";
import { resolve } from "node:path";
import { describe, expect, it } from "vitest";
import {
	BindingRegistry,
	presentEvent,
	type ClientEvent,
	type Viewer
} from "$lib/presentation/eventBindings";
import { replayTailToLog, type TailEnvelope } from "$lib/chat/playLog/tailReplay";
import type { LogLine } from "$lib/chat/playLog/logEvent";
import { bindingBody } from "../bindingFile";

/**
 * The public `play_denied` line. The engine emits the event for a denied play
 * and names the restriction that denied it; each mod binds only its own
 * reason, so a denial by any other restriction posts no line.
 */

const MODS_ROOT = resolve(__dirname, "../../../../../mods");

function readModJson(modId: string, relativePath: string): Record<string, unknown> {
	return JSON.parse(readFileSync(resolve(MODS_ROOT, modId, relativePath), "utf8"));
}

function registryOfMod(modId: string, bindingFile: string, bindingId: string): BindingRegistry {
	const registry = new BindingRegistry();
	registry.ingestDefs({
		presentations: [
			{
				id: bindingId,
				def_hash: "0123456789abcdef",
				...readModJson(modId, bindingFile)
			}
		]
	});
	return registry;
}

const VIEWER: Viewer = { seat: "bea" };

function denied(reasonId: string, overrides: Partial<ClientEvent> = {}): ClientEvent {
	return {
		id: "play_denied",
		actor: "ann",
		sequence: 9,
		payload: { player: "ann", reason_id: reasonId },
		replayed: false,
		...overrides
	};
}

describe("play_denied: the force_play line", () => {
	const registry = registryOfMod(
		"force_play",
		"presentations/denied_log.json",
		"force_play:denied_log"
	);

	it("logs the held-draw refusal with the acting seat", () => {
		const outputs = presentEvent(registry, denied("force_play:forced_play"), VIEWER);

		expect(outputs).toHaveLength(1);
		const line = outputs[0]!.line!;
		expect(["force_play:denied_1", "force_play:denied_2"]).toContain(line.key);
		expect(line.params).toEqual({ name: "ann" });
	});

	it("logs nothing for a denial of another restriction", () => {
		expect(presentEvent(registry, denied("uni:turn_order"), VIEWER)).toEqual([]);
		expect(presentEvent(registry, denied("no_bluffing:drawn_four"), VIEWER)).toEqual([]);
	});

	it("names every variant key in every locale the mod ships", () => {
		const keys = bindingVariantKeys("force_play", "presentations/denied_log.json");
		expect(keys.length).toBeGreaterThan(0);
		for (const locale of ["en", "de", "es", "it", "ja", "ko", "ru", "uk", "zh"]) {
			const texts = readModJson("force_play", `texts/${locale}.json`);
			for (const key of keys) {
				expect(typeof texts[key], `${locale} lacks ${key}`).toBe("string");
			}
		}
	});
});

describe("play_denied: the no_bluffing line", () => {
	const registry = registryOfMod(
		"no_bluffing",
		"presentations/drawn_four_log.json",
		"no_bluffing:denied_log"
	);

	it("logs the bluffing +4 denial with the acting seat", () => {
		const outputs = presentEvent(registry, denied("no_bluffing:drawn_four"), VIEWER);

		expect(outputs).toHaveLength(1);
		const line = outputs[0]!.line!;
		expect(["no_bluffing:denied_1", "no_bluffing:denied_2"]).toContain(line.key);
		expect(line.params).toEqual({ name: "ann" });
	});

	it("logs nothing for a denial of another restriction", () => {
		expect(presentEvent(registry, denied("force_play:forced_play"), VIEWER)).toEqual([]);
	});

	it("names every variant key in the English texts", () => {
		const keys = bindingVariantKeys("no_bluffing", "presentations/drawn_four_log.json");
		const texts = readModJson("no_bluffing", "texts/en.json");
		for (const key of keys) {
			expect(typeof texts[key], `en lacks ${key}`).toBe("string");
		}
	});
});

describe("play_denied: the reconnect tail", () => {
	it("replays the denial line", () => {
		const registry = registryOfMod(
			"no_bluffing",
			"presentations/drawn_four_log.json",
			"no_bluffing:denied_log"
		);
		const posted: LogLine[] = [];
		const tail: TailEnvelope[] = [
			{
				sequence: 4,
				id: "play_denied",
				actor: "ann",
				replayed: true,
				payload: { player: "ann", reason_id: "no_bluffing:drawn_four" }
			}
		];

		replayTailToLog(
			tail,
			() => undefined,
			(line) => posted.push(line),
			{
				registry,
				getViewer: () => VIEWER
			}
		);

		expect(posted).toHaveLength(1);
		expect(["no_bluffing:denied_1", "no_bluffing:denied_2"]).toContain(posted[0]!.key);
	});
});

function bindingVariantKeys(modId: string, bindingFile: string): string[] {
	const binding = bindingBody(readModJson(modId, bindingFile)) as {
		cases: { present: { log: { variants: string[] } } }[];
	};
	return binding["cases"].flatMap((bindingCase) => bindingCase["present"]["log"]["variants"]);
}
