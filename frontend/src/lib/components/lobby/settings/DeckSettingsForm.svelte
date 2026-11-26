<script lang="ts">
	import Slider from "./Slider.svelte";
	import { storeDeckCatalog } from "$stores/deckCatalog.svelte";
	import { storeLobby } from "$stores/lobby.svelte";
	import { storeModTexts } from "$stores/modTexts.svelte";

	/** Whether the viewer may edit; a guest or joiner sees the values only. */
	let { disabled = false }: { disabled?: boolean } = $props();

	// INFO: the form is built from the declarations of the selected deck's mods
	//       (`GET /api/decks` -> `setting_decls`). No setting is named here.
	let declarations = $derived.by(() => {
		const deck = storeLobby.current?.settings.deck;
		if (!deck?.id) return [];
		const entry = storeDeckCatalog.decks.find(
			(candidate) =>
				candidate.id === deck.id || candidate.id === `${deck.namespace ?? ""}:${deck.id}`
		);
		return entry?.setting_decls ?? [];
	});

	function valueOf(key: string, fallback: number): number {
		const bag = storeLobby.current?.settings.deck?.settings;
		const stored = bag?.[key];
		return typeof stored === "number" ? stored : fallback;
	}

	function textOf(key: string, fallback: string, params: Record<string, number> = {}): string {
		if (!key) return fallback;
		// INFO: reading `revision` re-renders the labels when a texts file loads.
		void storeModTexts.revision;
		return storeModTexts.resolve(key, params) ?? fallback;
	}

	function commit(key: string, value: number) {
		void storeLobby.updateSettings({ deck_settings: { [key]: value } });
	}
</script>

{#each declarations as decl (decl.key)}
	<Slider
		id={`deck-setting-${decl.key.replace(/[:_]/g, "-")}`}
		label={textOf(decl.label, decl.key)}
		value={valueOf(decl.key, decl.default)}
		min={decl.min ?? decl.default}
		max={decl.max ?? decl.default}
		step={decl.step}
		{disabled}
		format={(v) => textOf(decl.unit, String(v), { count: v })}
		oncommit={(v) => commit(decl.key, v)}
	/>
{/each}
