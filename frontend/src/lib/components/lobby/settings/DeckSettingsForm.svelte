<script lang="ts">
	import { MAX_LOBBY_MEMBERS } from "$lib/generated/schemas";
	import Slider from "./Slider.svelte";
	import { storeDeckCatalog, type DeckSettingDecl } from "$stores/deckCatalog.svelte";
	import { storeI18n } from "$stores/i18n.svelte";
	import { storeLobby } from "$stores/lobby.svelte";
	import { storeModTexts } from "$stores/modTexts.svelte";
	import { SettingCommitFeedback } from "$lib/lobby/settingCommit.svelte";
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

	// INFO: a description is a mod text key; a key that does not resolve shows
	//       nothing, never the raw key.
	function helpOf(key: string | undefined): string | undefined {
		if (!key) return undefined;
		void storeModTexts.revision;
		// INFO: an unknown namespaced key resolves to itself; that is not help text.
		const text = storeModTexts.resolve(key, {});
		return text === null || text === key ? undefined : text;
	}

	const feedback = new SettingCommitFeedback();

	function commit(decl: DeckSettingDecl, value: number) {
		void feedback.commit(
			decl.key,
			value,
			() => storeLobby.updateSettings({ deck_settings: { [decl.key]: value } }),
			() => {
				const stored = storeLobby.current?.settings.deck?.settings?.[decl.key];
				return typeof stored === "number" ? stored : undefined;
			},
			(shown) => textOf(decl.unit, String(shown), { count: shown })
		);
	}

	const catalogMissing = $derived(storeDeckCatalog.decks.length === 0);
	const showLoading = $derived(storeDeckCatalog.isLoading && catalogMissing);
	const showError = $derived(storeDeckCatalog.error && catalogMissing && !showLoading);
</script>

{#if showLoading}
	<p class="deck-settings-hint" role="status">
		{m.lobby_settings_deck_settings_loading({}, { locale: storeI18n.locale })}
	</p>
{:else if showError}
	<div class="deck-settings-error" role="alert">
		<span>{m.lobby_settings_deck_settings_error({}, { locale: storeI18n.locale })}</span>
		<button type="button" onclick={() => void storeDeckCatalog.fetchDecks(true)}>
			{m.lobby_settings_deck_settings_retry({}, { locale: storeI18n.locale })}
		</button>
	</div>
{:else if !storeLobby.current?.settings.deck?.id}
	<p class="deck-settings-hint">
		{m.lobby_settings_deck_settings_hint({}, { locale: storeI18n.locale })}
	</p>
{/if}
{#each showLoading || showError ? [] : declarations as decl (decl.key)}
	{@const sliderMax = maxOf(decl.key, decl.max ?? decl.default, decl.min ?? 1)}
	<Slider
		id={`deck-setting-${decl.key.replace(/[:_]/g, "-")}`}
		label={textOf(decl.label, decl.key)}
		min={decl.min ?? decl.default}
		max={sliderMax}
		value={Math.min(valueOf(decl.key, decl.default), sliderMax)}
		step={decl.step}
		{disabled}
		revision={feedback.revisionOf(decl.key)}
		format={(v) => textOf(decl.unit, String(v), { count: v })}
		oncommit={(v) => commit(decl, v)}
	/>
	{#if helpOf(decl.description)}
		<p class="deck-setting-help">{helpOf(decl.description)}</p>
	{/if}
	{#if feedback.noticeOf(decl.key)}
		<p class="deck-setting-notice" role="alert">{feedback.noticeOf(decl.key)}</p>
	{/if}
{/each}

<style>
	.deck-settings-hint,
	.deck-setting-help {
		margin: 0;
		font-size: 13px;
		color: var(--text);
	}

	.deck-setting-notice {
		margin: 0;
		font-size: 13px;
		color: var(--accent);
	}

	.deck-settings-error {
		display: flex;
		align-items: center;
		gap: var(--space-3);
		font-size: 13px;
		color: var(--text);
	}
</style>
