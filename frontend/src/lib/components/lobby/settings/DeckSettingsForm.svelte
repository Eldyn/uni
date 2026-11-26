<script lang="ts">
	import { MAX_LOBBY_MEMBERS } from "$lib/generated/schemas";
	import Slider from "./Slider.svelte";
	import { storeDeckCatalog } from "$stores/deckCatalog.svelte";
	import { storeI18n } from "$stores/i18n.svelte";
	import { storeLobby } from "$stores/lobby.svelte";
	import { storeModTexts } from "$stores/modTexts.svelte";
	import * as m from "$lib/paraglide/messages.js";

	const RESERVED_DEAL_CARDS = 2;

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

	const handSetting = $derived.by(() => {
		const ref = storeLobby.current?.settings.deck?.deal?.hand_size;
		return typeof ref === "string" && ref.startsWith("@settings.")
			? ref.slice("@settings.".length)
			: undefined;
	});

	const cardCount = $derived(
		Object.values(storeLobby.current?.settings.deck?.cards ?? {}).reduce(
			(total, count) => total + count,
			0
		)
	);

	const seats = $derived(
		Math.max(1, storeLobby.current?.settings.max_players ?? MAX_LOBBY_MEMBERS)
	);

	function maxOf(key: string, declared: number, floor: number): number {
		if (key !== handSetting || cardCount <= 0) return declared;
		// INFO: one card opens the discard and one stays in the draw pile. The
		//       server caps at this lobby's seat count; the contract ceiling is
		//       a fallback for payloads that do not carry max_players yet.
		const room = Math.max(0, cardCount - RESERVED_DEAL_CARDS);
		return Math.min(declared, Math.max(floor, Math.floor(room / seats)));
	}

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

{#if !storeLobby.current?.settings.deck?.id}
	<p class="deck-settings-hint">
		{m.lobby_settings_deck_settings_hint({}, { locale: storeI18n.locale })}
	</p>
{/if}
{#each declarations as decl (decl.key)}
	{@const sliderMax = maxOf(decl.key, decl.max ?? decl.default, decl.min ?? 1)}
	<Slider
		id={`deck-setting-${decl.key.replace(/[:_]/g, "-")}`}
		label={textOf(decl.label, decl.key)}
		min={decl.min ?? decl.default}
		max={sliderMax}
		value={Math.min(valueOf(decl.key, decl.default), sliderMax)}
		step={decl.step}
		{disabled}
		format={(v) => textOf(decl.unit, String(v), { count: v })}
		oncommit={(v) => commit(decl.key, v)}
	/>
{/each}

<style>
	.deck-settings-hint {
		margin: 0;
		font-size: 13px;
		color: var(--text);
	}
</style>
