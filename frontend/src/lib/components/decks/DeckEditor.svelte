<!-- The deck editor: name, description, visibility, the base deck, its required
     mods and up to every installed mod, card counts, declared settings, the
     missing-mod panel, the resolved card total and the exact save payload. -->
<script lang="ts">
	import { untrack } from "svelte";
	import { storeI18n } from "$stores/i18n.svelte";
	import * as m from "$lib/paraglide/messages.js";
	import DeckPanel from "$components/decks/DeckPanel.svelte";
	import DeckVisibilityPicker from "$components/decks/DeckVisibilityPicker.svelte";
	import {
		baseDeckCardKinds,
		baseDeckKey,
		baseDeckSettingDecls,
		baseDeckSettings,
		buildDeckPayload,
		buildInlineDeckPayload,
		DECK_DESCRIPTION_LIMIT,
		DECK_NAME_LIMIT,
		findBaseDeck,
		missingMods,
		modChoices,
		seedDeckDraft,
		seedDraftFromSnapshot,
		snapshotBaseKey,
		totalCards,
		validateDeckDraft,
		validateInlineDraft,
		type DeckActionOutcome,
		type DeckDraft,
		type DeckDraftError,
		type DeckInlinePayload,
		type DeckSnapshot
	} from "$lib/decks/deckEditor";
	import {
		storeDecks,
		type DeckBaseDeck,
		type DeckFailure,
		type DeckModRow,
		type DeckRow
	} from "$stores/decksStore.svelte";

	let {
		deckId = null,
		mode = "stored",
		snapshot = null,
		activeMods = [],
		onback,
		onsaved = null,
		onapply = null,
		onapplied = null
	}: {
		/** The deck to edit; null starts a new deck. */
		deckId?: number | null;
		/** `inline` edits the lobby's current snapshot and has no metadata. */
		mode?: "stored" | "inline";
		/** The server-authored lobby snapshot, for `inline` mode. */
		snapshot?: DeckSnapshot | null;
		/** The lobby's active mods, for `inline` mode. */
		activeMods?: string[];
		onback: () => void;
		onsaved?: ((deckId: number) => void) | null;
		onapply?: ((payload: DeckInlinePayload) => Promise<DeckActionOutcome>) | null;
		onapplied?: (() => void) | null;
	} = $props();

	const locale = $derived(storeI18n.locale);
	const isInline = $derived(mode === "inline");

	type EditorStatus =
		| "loading"
		| "ready"
		| "empty"
		| "error"
		| "unavailable"
		| "not_found"
		| "guest"
		| "unauthorized";

	let status = $state<EditorStatus>("loading");
	let failure = $state<DeckFailure | null>(null);
	let bases = $state<DeckBaseDeck[]>([]);
	let mods = $state<DeckModRow[]>([]);
	let original = $state<DeckRow | null>(null);
	let draft = $state<DeckDraft | null>(null);

	let savePending = $state(false);
	let saveFailure = $state<DeckFailure | null>(null);
	let applyFailure = $state<DeckActionOutcome | null>(null);
	let attempted = $state(false);
	let cardLimitRejected = $state(false);
	let settingsRejected = $state(false);
	let cardLimit = $state<number | null>(null);

	const base = $derived(draft === null ? null : findBaseDeck(bases, draft.baseKey));
	const choices = $derived(modChoices(base, mods));
	const missing = $derived(draft === null ? [] : missingMods(draft, mods));
	const cardKinds = $derived(baseDeckCardKinds(base));
	const decls = $derived(baseDeckSettingDecls(base));
	const total = $derived(draft === null ? null : totalCards(draft, base));
	const overLimit = $derived(total !== null && cardLimit !== null && total > cardLimit);
	const payload = $derived(
		draft === null
			? null
			: isInline
				? buildInlineDeckPayload(draft, base)
				: buildDeckPayload(draft, base)
	);
	const preview = $derived(payload === null ? "" : JSON.stringify(payload, null, 2));
	const errors = $derived(
		draft === null ? [] : isInline ? validateInlineDraft(draft) : validateDeckDraft(draft)
	);
	const baseMissing = $derived(draft !== null && draft.baseKey.trim() !== "" && base === null);
	const descriptionCount = $derived(draft === null ? 0 : [...draft.description].length);
	const canSave = $derived(draft !== null && missing.length === 0 && !savePending);

	function failureStatus(value: DeckFailure): EditorStatus {
		if (value.code === "unavailable") return "unavailable";
		if (value.code === "not_found") return "not_found";
		if (value.code === "guest" || value.code === "forbidden") return "guest";
		if (value.code === "unauthorised") return "unauthorized";
		return "error";
	}

	async function load(): Promise<void> {
		status = "loading";
		saveFailure = null;
		applyFailure = null;
		attempted = false;
		cardLimitRejected = false;
		settingsRejected = false;
		cardLimit = null;

		const deckPromise: Promise<{ ok: true; data: DeckRow } | DeckFailure | null> =
			isInline || deckId === null ? Promise.resolve(null) : storeDecks.getDeck(deckId);
		const [deckResult, basesResult, modsResult, slotsResult] = await Promise.all([
			deckPromise,
			storeDecks.loadBaseDecks(),
			storeDecks.loadModCatalog(),
			storeDecks.loadSlots()
		]);

		if (deckResult !== null && !deckResult.ok) {
			failure = deckResult;
			status = failureStatus(deckResult);
			return;
		}
		if (!basesResult.ok) {
			failure = basesResult;
			status = failureStatus(basesResult);
			return;
		}
		if (!modsResult.ok) {
			failure = modsResult;
			status = failureStatus(modsResult);
			return;
		}

		bases = basesResult.data;
		mods = modsResult.data;
		cardLimit = slotsResult.ok ? slotsResult.data.card_limit : null;

		if (isInline) {
			if (bases.length === 0) {
				status = "empty";
				return;
			}
			const named = findBaseDeck(bases, snapshotBaseKey(snapshot));
			const startBase = named ?? bases.find((entry) => entry.valid) ?? bases[0] ?? null;
			draft = seedDraftFromSnapshot(startBase, named === null ? null : snapshot, activeMods);
			status = "ready";
			return;
		}

		const loadedDeck = deckResult !== null && deckResult.ok ? deckResult.data : null;
		if (loadedDeck !== null && !loadedDeck.owned) {
			// INFO: edit is owner-only; the server answers a non-owner update
			//       exactly like a missing deck.
			status = "not_found";
			return;
		}

		original = loadedDeck;

		if (bases.length === 0 && loadedDeck === null) {
			status = "empty";
			return;
		}

		const startBase =
			loadedDeck !== null
				? findBaseDeck(bases, loadedDeck.base_deck)
				: (bases.find((entry) => entry.valid) ?? bases[0] ?? null);
		draft = seedDeckDraft(startBase, loadedDeck);
		status = "ready";
	}

	$effect(() => {
		// INFO: the id and mode are read here, so opening another deck or
		// INFO: switching to the inline form reloads it. `load` reads store
		// INFO: state synchronously and writes it back, so it stays untracked
		// INFO: or the effect reloads itself forever.
		void deckId;
		void mode;
		untrack(() => {
			void load();
		});
	});

	function errorText(code: DeckDraftError): string {
		if (code === "name_required") return m.decks_editor_name_required({}, { locale });
		if (code === "name_too_long")
			return m.decks_editor_name_too_long({ limit: DECK_NAME_LIMIT }, { locale });
		if (code === "description_too_long")
			return m.decks_editor_description_too_long({ limit: DECK_DESCRIPTION_LIMIT }, { locale });
		return m.decks_editor_base_required({}, { locale });
	}

	function fieldError(code: DeckDraftError): string | null {
		if (!errors.includes(code)) return null;
		// INFO: an empty name is normal until the first save attempt; a value
		// that is too long is worth saying at once.
		if (code === "name_required" && !attempted) return null;
		return errorText(code);
	}

	function selectBase(key: string): void {
		if (draft === null) return;
		const next = findBaseDeck(bases, key);
		draft.baseKey = key;
		draft.cards = { ...(next?.cards ?? {}) };
		draft.settings = baseDeckSettings(next);
		draft.mods = [...(next?.mods ?? [])];
		cardLimitRejected = false;
		settingsRejected = false;
	}

	function selectVisibility(value: DeckDraft["visibility"]): void {
		if (draft === null) return;
		draft.visibility = value;
	}

	function toggleMod(id: string, on: boolean): void {
		if (draft === null) return;
		draft.mods = on
			? draft.mods.includes(id)
				? draft.mods
				: [...draft.mods, id]
			: draft.mods.filter((value) => value !== id);
	}

	function setCardCount(kind: string, raw: string): void {
		if (draft === null) return;
		const parsed = Number.parseInt(raw, 10);
		draft.cards[kind] = Number.isFinite(parsed) && parsed > 0 ? parsed : 0;
		cardLimitRejected = false;
	}

	function stepCard(kind: string, delta: number): void {
		if (draft === null) return;
		draft.cards[kind] = Math.max(0, (draft.cards[kind] ?? 0) + delta);
		cardLimitRejected = false;
	}

	function setSetting(key: string, raw: string): void {
		if (draft === null) return;
		const decl = decls.find((entry) => entry.key === key);
		const parsed = Number.parseInt(raw, 10);
		let value = Number.isFinite(parsed) ? parsed : (decl?.default ?? 0);
		if (decl?.min !== undefined) value = Math.max(decl.min, value);
		if (decl?.max !== undefined) value = Math.min(decl.max, value);
		draft.settings[key] = value;
		settingsRejected = false;
	}

	async function save(event: SubmitEvent): Promise<void> {
		event.preventDefault();
		if (draft === null || savePending) return;
		attempted = true;
		saveFailure = null;
		applyFailure = null;

		if (errors.length > 0 || missing.length > 0) return;

		if (isInline) {
			if (onapply === null) return;
			const inlineBody = buildInlineDeckPayload(draft, base);
			savePending = true;
			const outcome = await onapply(inlineBody);
			savePending = false;
			if (outcome.ok) {
				onapplied?.();
				return;
			}
			applyFailure = outcome;
			cardLimitRejected = /card/i.test(outcome.detail ?? "");
			settingsRejected = /setting/i.test(outcome.detail ?? "");
			return;
		}

		const body = buildDeckPayload(draft, base);
		savePending = true;
		const result =
			deckId === null
				? await storeDecks.createDeck(body)
				: await storeDecks.updateDeck(deckId, body);
		savePending = false;

		if (result.ok) {
			onsaved?.(result.data.deck_id);
			return;
		}

		saveFailure = result;
		// INFO: the card limit is the one refusal the client cannot predict,
		//       so the server's detail marks the panel it names.
		cardLimitRejected = /card/i.test(result.detail);
		settingsRejected = /setting/i.test(result.detail);
		if (result.code === "not_found") status = "not_found";
	}

	function saveFailureTitle(value: DeckFailure): string {
		if (value.code === "missing_mods") return m.decks_editor_error_missing_mods({}, { locale });
		if (value.code === "invalid_input") return m.decks_editor_error_invalid({}, { locale });
		if (value.code === "slots_full") return m.decks_copy_slots_full({}, { locale });
		if (value.code === "guest" || value.code === "unauthorised")
			return m.decks_unauthorized_title({}, { locale });
		return m.decks_editor_error_save({}, { locale });
	}

	function inlineFailureTitle(value: DeckActionOutcome): string {
		if (value.code === "not_host") return m.decks_lobby_error_not_host({}, { locale });
		if (value.code === "lobby_not_found") return m.decks_lobby_error_not_found({}, { locale });
		if (value.code === "invalid_payload") return m.decks_lobby_error_invalid({}, { locale });
		return m.decks_lobby_error_generic({}, { locale });
	}

	/** `used / limit` when both are known, `used` without a limit, or a dash. */
	function cardUsageText(value: number | null): string {
		if (value === null) return m.decks_cards_unknown({}, { locale });
		if (cardLimit === null) return m.decks_cards_used({ used: value }, { locale });
		return m.decks_cards_usage({ used: value, limit: cardLimit }, { locale });
	}
</script>

<div class="deck-editor">
	<button type="button" class="deck-back font-tiny" onclick={onback}>
		<i class="pia pixelart-icons-font-arrow-left" aria-hidden="true"></i>
		{isInline
			? m.decks_lobby_inline_back({}, { locale })
			: deckId === null
				? m.decks_editor_back_browse({}, { locale })
				: m.decks_editor_back({}, { locale })}
	</button>

	{#if status === "loading"}
		<DeckPanel title={m.decks_loading({}, { locale })} />
	{:else if status === "empty"}
		<DeckPanel
			title={m.decks_editor_no_bases_title({}, { locale })}
			body={m.decks_editor_no_bases_body({}, { locale })}
		/>
	{:else if status === "unavailable"}
		<DeckPanel
			title={m.decks_unavailable_title({}, { locale })}
			body={m.decks_unavailable_body({}, { locale })}
		/>
	{:else if status === "not_found"}
		<DeckPanel
			title={m.decks_detail_not_found_title({}, { locale })}
			body={m.decks_detail_not_found_body({}, { locale })}
		/>
	{:else if status === "guest" || status === "unauthorized"}
		<DeckPanel
			title={m.decks_unauthorized_title({}, { locale })}
			body={m.decks_unauthorized_body({}, { locale })}
		/>
	{:else if status === "error"}
		<DeckPanel title={m.decks_error({}, { locale })} body={failure?.detail ?? ""} tone="danger">
			{#snippet action()}
				<button type="button" class="btn-secondary" onclick={load}>
					{m.decks_retry({}, { locale })}
				</button>
			{/snippet}
		</DeckPanel>
	{:else if draft}
		<header class="deck-editor-head">
			<h2>
				{isInline
					? m.decks_lobby_inline_title({}, { locale })
					: deckId === null
						? m.decks_editor_new_title({}, { locale })
						: m.decks_editor_title({}, { locale })}
			</h2>
			{#if original !== null}
				<p class="deck-editor-original font-tiny">{original.name}</p>
			{/if}
		</header>

		<form class="deck-editor-form" onsubmit={save} novalidate>
			{#if !isInline}
				<section class="deck-editor-section">
					<h3>{m.decks_editor_details({}, { locale })}</h3>

					<label class="deck-field">
						<span class="deck-field-label font-tiny">{m.decks_editor_name({}, { locale })}</span>
						<input
							class="deck-control"
							type="text"
							maxlength={DECK_NAME_LIMIT}
							disabled={savePending}
							bind:value={draft.name}
							placeholder={m.decks_editor_name_placeholder({}, { locale })}
							aria-invalid={fieldError("name_required") !== null ||
								fieldError("name_too_long") !== null}
						/>
					</label>
					{#if fieldError("name_required")}
						<p class="deck-editor-field-error font-tiny" role="alert">
							{fieldError("name_required")}
						</p>
					{/if}
					{#if fieldError("name_too_long")}
						<p class="deck-editor-field-error font-tiny" role="alert">
							{fieldError("name_too_long")}
						</p>
					{/if}

					<label class="deck-field">
						<span class="deck-field-label font-tiny">
							{m.decks_editor_description({}, { locale })}
						</span>
						<textarea
							class="deck-control deck-description"
							rows="3"
							maxlength={DECK_DESCRIPTION_LIMIT}
							disabled={savePending}
							bind:value={draft.description}
							placeholder={m.decks_editor_description_placeholder({}, { locale })}
							aria-invalid={fieldError("description_too_long") !== null}></textarea>
					</label>
					<p class="deck-editor-hint font-tiny">
						{m.decks_editor_description_counter(
							{ count: descriptionCount, limit: DECK_DESCRIPTION_LIMIT },
							{ locale }
						)}
					</p>
					{#if fieldError("description_too_long")}
						<p class="deck-editor-field-error font-tiny" role="alert">
							{fieldError("description_too_long")}
						</p>
					{/if}

					<h3>{m.decks_visibility({}, { locale })}</h3>
					<DeckVisibilityPicker
						value={draft.visibility}
						pending={savePending}
						onselect={selectVisibility}
					/>
				</section>
			{/if}

			<section class="deck-editor-section">
				<h3>{m.decks_field_base_deck({}, { locale })}</h3>
				<label class="deck-field">
					<span class="deck-field-label font-tiny">
						{m.decks_editor_base({}, { locale })}
					</span>
					<select
						class="deck-control font-tiny"
						disabled={savePending}
						value={draft.baseKey}
						onchange={(event) => selectBase(event.currentTarget.value)}
						aria-invalid={fieldError("base_required") !== null}
					>
						{#if draft.baseKey === ""}
							<option value="">{m.decks_editor_base_choose({}, { locale })}</option>
						{/if}
						{#each bases as entry (baseDeckKey(entry))}
							<option value={baseDeckKey(entry)}>
								{entry.name} · {baseDeckKey(entry)}
							</option>
						{/each}
					</select>
				</label>
				{#if fieldError("base_required")}
					<p class="deck-editor-field-error font-tiny" role="alert">
						{fieldError("base_required")}
					</p>
				{/if}
				<p class="deck-editor-hint font-tiny">{m.decks_editor_base_hint({}, { locale })}</p>
				{#if baseMissing}
					<p class="deck-editor-field-error font-tiny" role="alert">
						{m.decks_editor_base_missing({}, { locale })}
					</p>
				{/if}
			</section>

			<section class="deck-editor-section">
				<h3>{m.decks_field_mods({}, { locale })}</h3>
				<p class="deck-editor-hint font-tiny">{m.decks_editor_mods_hint({}, { locale })}</p>
				{#if choices.length === 0}
					<p class="deck-editor-hint font-tiny">{m.decks_editor_mods_empty({}, { locale })}</p>
				{:else}
					<ul class="deck-mod-toggles">
						{#each choices as choice (choice.id)}
							<li>
								<label
									class="deck-mod-toggle pixel-bordered"
									data-required={choice.required}
									data-unavailable={!choice.ok}
								>
									<input
										type="checkbox"
										checked={draft.mods.includes(choice.id)}
										disabled={choice.required || !choice.ok || savePending}
										onchange={(event) => toggleMod(choice.id, event.currentTarget.checked)}
									/>
									<span class="deck-mod-id font-tiny">{choice.id}</span>
									{#if choice.required}
										<span class="deck-mod-badge">
											{m.decks_editor_mod_required({}, { locale })}
										</span>
									{/if}
									{#if !choice.ok}
										<span class="deck-mod-badge deck-mod-badge-bad">
											{m.decks_editor_mod_unavailable({}, { locale })}
										</span>
									{/if}
								</label>
							</li>
						{/each}
					</ul>
				{/if}
			</section>

			{#if missing.length > 0}
				<section class="deck-editor-section deck-editor-missing" role="alert">
					<h3>{m.decks_missing_mods_title({}, { locale })}</h3>
					<p class="deck-editor-hint font-tiny">
						{m.decks_editor_missing_body({}, { locale })}
					</p>
					<ul class="deck-missing-list">
						{#each missing as modId (modId)}
							<li class="deck-missing pixel-bordered">
								<span class="deck-missing-id">{modId}</span>
								<span class="deck-missing-needs">{m.decks_missing_mods_needs({}, { locale })}</span>
							</li>
						{/each}
					</ul>
				</section>
			{/if}

			<section
				class="deck-editor-section"
				class:deck-editor-field-rejected={cardLimitRejected}
				data-invalid={cardLimitRejected}
			>
				<h3>{m.decks_editor_cards({}, { locale })}</h3>
				<p class="deck-editor-total" aria-live="polite" data-over-limit={overLimit}>
					{cardUsageText(total)}
				</p>
				{#if overLimit && cardLimit !== null}
					<p class="deck-editor-field-error font-tiny" role="status">
						{m.decks_cards_over_limit({ limit: cardLimit }, { locale })}
					</p>
				{/if}
				{#if total === null}
					<p class="deck-editor-hint font-tiny">
						{m.decks_editor_cards_unknown_hint({}, { locale })}
					</p>
				{/if}
				{#if cardLimitRejected}
					<p class="deck-editor-field-error font-tiny" role="alert">
						{m.decks_editor_card_limit({}, { locale })}
					</p>
				{/if}

				{#if cardKinds.length === 0}
					<p class="deck-editor-hint font-tiny">{m.decks_editor_cards_empty({}, { locale })}</p>
				{:else}
					<ul class="deck-card-list">
						{#each cardKinds as kind (kind)}
							{@const count = draft.cards[kind] ?? 0}
							<li class="deck-card-row">
								<span class="deck-card-kind font-tiny">{kind}</span>
								<div class="deck-stepper">
									<button
										type="button"
										class="deck-step"
										disabled={count <= 0 || savePending}
										aria-label={m.decks_editor_card_fewer({ kind }, { locale })}
										onclick={() => stepCard(kind, -1)}
									>
										−
									</button>
									<input
										class="deck-control deck-card-input font-tiny"
										type="number"
										min="0"
										step="1"
										value={count}
										disabled={savePending}
										aria-label={m.decks_editor_card_count({ kind }, { locale })}
										oninput={(event) => setCardCount(kind, event.currentTarget.value)}
									/>
									<button
										type="button"
										class="deck-step"
										disabled={savePending}
										aria-label={m.decks_editor_card_more({ kind }, { locale })}
										onclick={() => stepCard(kind, 1)}
									>
										+
									</button>
								</div>
							</li>
						{/each}
					</ul>
				{/if}
				<p class="deck-editor-hint font-tiny">{m.decks_editor_cards_hint({}, { locale })}</p>
			</section>

			<section
				class="deck-editor-section"
				class:deck-editor-field-rejected={settingsRejected}
				data-invalid={settingsRejected}
			>
				<h3>{m.decks_editor_settings({}, { locale })}</h3>
				{#if settingsRejected}
					<p class="deck-editor-field-error font-tiny" role="alert">
						{m.decks_editor_setting_invalid({}, { locale })}
					</p>
				{/if}
				{#if decls.length === 0}
					<p class="deck-editor-hint font-tiny">
						{m.decks_editor_settings_empty({}, { locale })}
					</p>
				{:else}
					<ul class="deck-setting-list">
						{#each decls as decl (decl.key)}
							<li class="deck-setting-row">
								<label class="deck-field">
									<span class="deck-field-label font-tiny">
										{decl.label || decl.key}
										{#if decl.unit}<span class="deck-setting-unit">({decl.unit})</span>{/if}
									</span>
									<input
										class="deck-control deck-setting-input font-tiny"
										type="number"
										step={decl.step}
										min={decl.min}
										max={decl.max}
										value={draft.settings[decl.key] ?? decl.default}
										disabled={savePending}
										aria-label={decl.label || decl.key}
										oninput={(event) => setSetting(decl.key, event.currentTarget.value)}
									/>
								</label>
							</li>
						{/each}
					</ul>
				{/if}
			</section>

			<section class="deck-editor-section">
				<h3>{m.decks_editor_preview({}, { locale })}</h3>
				<p class="deck-editor-hint font-tiny">{m.decks_editor_preview_hint({}, { locale })}</p>
				<pre
					class="deck-editor-preview"
					aria-label={m.decks_editor_preview({}, { locale })}>{preview}</pre>
			</section>

			{#if saveFailure}
				<div class="deck-editor-error pixel-bordered" role="alert">
					<p class="deck-editor-error-title">{saveFailureTitle(saveFailure)}</p>
					{#if saveFailure.detail}
						<p class="deck-editor-error-detail font-tiny">
							{m.decks_editor_error_detail({}, { locale })}: {saveFailure.detail}
						</p>
					{/if}
					{#if saveFailure.missing_mods && saveFailure.missing_mods.length > 0}
						<ul class="deck-missing-list">
							{#each saveFailure.missing_mods as modId (modId)}
								<li class="deck-missing pixel-bordered">
									<span class="deck-missing-id">{modId}</span>
									<span class="deck-missing-needs"
										>{m.decks_missing_mods_needs({}, { locale })}</span
									>
								</li>
							{/each}
						</ul>
					{/if}
				</div>
			{/if}

			{#if applyFailure}
				<div class="deck-editor-error pixel-bordered" role="alert">
					<p class="deck-editor-error-title">{inlineFailureTitle(applyFailure)}</p>
					{#if applyFailure.detail}
						<p class="deck-editor-error-detail font-tiny">
							{m.decks_editor_error_detail({}, { locale })}: {applyFailure.detail}
						</p>
					{/if}
				</div>
			{/if}

			<div class="deck-editor-actions">
				<button type="submit" class="btn" disabled={!canSave} aria-busy={savePending}>
					{isInline
						? savePending
							? m.decks_lobby_applying({}, { locale })
							: m.decks_lobby_apply({}, { locale })
						: savePending
							? m.decks_editor_saving({}, { locale })
							: m.decks_editor_save({}, { locale })}
				</button>
				<button type="button" class="btn-secondary" disabled={savePending} onclick={onback}>
					{m.decks_editor_cancel({}, { locale })}
				</button>
			</div>
		</form>
	{/if}
</div>

<style>
	.deck-editor {
		display: flex;
		flex-direction: column;
		gap: 1rem;
		max-width: 52rem;
	}

	.deck-back {
		display: inline-flex;
		align-items: center;
		gap: var(--space-2);
		align-self: flex-start;
		min-height: 44px;
		padding: 0 var(--space-2);
		background: transparent;
		border: none;
		color: var(--accent);
		cursor: pointer;
	}

	.deck-editor-head h2 {
		margin: 0;
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 1.35rem;
		letter-spacing: 0.04em;
		text-transform: uppercase;
		color: var(--text-h);
	}

	.deck-editor-original {
		margin: 0.2rem 0 0;
		color: var(--text);
		overflow-wrap: anywhere;
	}

	.deck-editor-form {
		display: flex;
		flex-direction: column;
		gap: 1rem;
	}

	.deck-editor-section {
		display: flex;
		flex-direction: column;
		gap: var(--space-2);
		padding: var(--space-3);
		border: 2px solid var(--border);
		background: var(--surface-deep);
	}

	.deck-editor-section h3 {
		margin: 0;
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 0.95rem;
		letter-spacing: 0.06em;
		text-transform: uppercase;
		color: var(--text-h);
	}

	.deck-editor-field-error {
		margin: 0;
		color: var(--danger);
	}

	.deck-editor-hint {
		margin: 0;
		color: var(--text);
	}

	.deck-editor-total {
		margin: 0;
		font-family: var(--pypx);
		font-weight: 800;
		color: var(--text-h);
	}

	.deck-editor-total[data-over-limit="true"] {
		color: var(--danger);
	}

	.deck-editor-field-rejected {
		border-color: color-mix(in srgb, var(--danger) 55%, var(--border));
	}

	.deck-field {
		display: flex;
		flex-direction: column;
		gap: 0.2rem;
		min-width: 0;
	}

	.deck-field-label {
		color: var(--backdrop-text);
		letter-spacing: 0.06em;
		text-transform: uppercase;
	}

	.deck-control {
		width: 100%;
		min-width: 0;
		min-height: 44px;
		padding: 0.35rem 0.45rem;
		border: 1px solid var(--surface);
		border-radius: 0;
		background: var(--surface);
		color: var(--text-h);
	}

	.deck-description {
		resize: vertical;
	}

	.deck-mod-toggles {
		display: flex;
		flex-wrap: wrap;
		gap: var(--space-2);
		margin: 0;
		padding: 0;
		list-style: none;
	}

	.deck-mod-toggle {
		display: flex;
		align-items: center;
		gap: var(--space-2);
		min-height: 44px;
		padding: 0 var(--space-2);
		color: var(--text);
		cursor: pointer;
		--pc-fill: var(--surface);
		--pc-border: var(--border);
	}

	.deck-mod-toggle[data-required="true"] {
		cursor: default;
		--pc-border: var(--gold);
	}

	.deck-mod-toggle[data-unavailable="true"] {
		opacity: 0.7;
		--pc-border: var(--danger);
	}

	.deck-mod-toggle input {
		width: 18px;
		height: 18px;
		accent-color: var(--accent);
	}

	.deck-mod-id {
		overflow-wrap: anywhere;
	}

	.deck-mod-badge {
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 0.62rem;
		letter-spacing: 0.06em;
		text-transform: uppercase;
		color: var(--gold);
	}

	.deck-mod-badge-bad {
		color: var(--danger);
	}

	.deck-editor-missing {
		border-color: color-mix(in srgb, var(--danger) 55%, var(--border));
	}

	.deck-missing-list {
		display: flex;
		flex-wrap: wrap;
		gap: var(--space-2);
		margin: 0;
		padding: 0;
		list-style: none;
	}

	.deck-missing {
		display: inline-flex;
		flex-direction: column;
		gap: 0.1rem;
		padding: 1px calc(var(--space-2) + 2px);
		font-family: var(--tiny);
		font-size: var(--text-small);
		--pc-fill: var(--surface-deep);
		--pc-border: var(--danger);
		color: var(--danger);
		overflow-wrap: anywhere;
	}

	.deck-missing-id {
		font-weight: 700;
	}

	.deck-missing-needs {
		font-size: 0.68rem;
		letter-spacing: 0;
		color: var(--text);
	}

	.deck-card-list,
	.deck-setting-list {
		display: grid;
		grid-template-columns: repeat(auto-fit, minmax(14rem, 1fr));
		gap: var(--space-2) var(--space-3);
		margin: 0;
		padding: 0;
		list-style: none;
	}

	.deck-card-row {
		display: flex;
		align-items: center;
		justify-content: space-between;
		gap: var(--space-2);
		min-width: 0;
	}

	.deck-card-kind {
		overflow-wrap: anywhere;
	}

	.deck-stepper {
		display: flex;
		align-items: center;
		gap: 0.25rem;
	}

	.deck-step {
		width: 44px;
		height: 44px;
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 1.1rem;
		color: var(--text-h);
		background: var(--surface);
		border: 1px solid var(--border);
		cursor: pointer;
	}

	.deck-step:disabled {
		opacity: 0.5;
		cursor: not-allowed;
	}

	.deck-card-input,
	.deck-setting-input {
		width: 5rem;
		text-align: center;
	}

	.deck-setting-unit {
		margin-left: 0.25rem;
		opacity: 0.8;
	}

	.deck-editor-preview {
		max-height: 18rem;
		margin: 0;
		padding: var(--space-2);
		overflow: auto;
		font-family: var(--monogram);
		font-size: var(--text-small);
		color: var(--text-h);
		background: var(--surface);
		border: 1px solid var(--border);
	}

	.deck-editor-error {
		display: flex;
		flex-direction: column;
		gap: var(--space-2);
		padding: var(--space-3);
		--pc-fill: var(--surface-deep);
		--pc-border: var(--danger);
	}

	.deck-editor-error-title {
		margin: 0;
		font-family: var(--pypx);
		font-weight: 800;
		color: var(--danger);
	}

	.deck-editor-error-detail {
		margin: 0;
		color: var(--text-h);
		overflow-wrap: anywhere;
	}

	.deck-editor-actions {
		display: flex;
		flex-wrap: wrap;
		gap: var(--space-2);
	}

	.deck-editor-actions .btn,
	.deck-editor-actions .btn-secondary {
		min-height: 44px;
	}
</style>
