<!-- The lobby's saved-deck picker, its inline editor and the save-as-mine
     action. The host changes the deck; every member can save the current
     configuration into their own slots. No action is applied locally: the
     server's lobby_updated is the only source of the new settings. -->
<script lang="ts">
	import { onMount } from "svelte";
	import { storeAuth } from "$stores/auth.svelte";
	import { storeI18n } from "$stores/i18n.svelte";
	import { storeNavigation } from "$stores/navigation.svelte";
	import * as m from "$lib/paraglide/messages.js";
	import { storeLobby, type SettingsUpdateResult } from "$stores/lobby.svelte";
	import {
		storeDecks,
		type DeckFailure,
		type DeckRow,
		type DeckListStatus
	} from "$stores/decksStore.svelte";
	import DeckAvailabilityBadge from "$components/decks/DeckAvailabilityBadge.svelte";
	import DeckEditor from "$components/decks/DeckEditor.svelte";
	import DeckVisibilityBadge from "$components/decks/DeckVisibilityBadge.svelte";
	import LobbySaveDeckDialog from "$components/decks/LobbySaveDeckDialog.svelte";
	import { deckInScope, type DeckScope } from "$lib/decks/decksFormat";
	import type { DeckInlinePayload } from "$lib/decks/deckEditor";

	const locale = $derived(storeI18n.locale);
	const SCOPES: DeckScope[] = ["own", "friends", "public"];

	const signedIn = $derived(storeAuth.isLoggedIn);
	const isHost = $derived(storeAuth.username === storeLobby.current?.host);
	/** A started match freezes the deck: no select, apply or save. */
	const locked = $derived(storeLobby.current?.status === "in-game");
	const deck = $derived(storeLobby.current?.settings.deck ?? null);
	const savedUid = $derived(storeLobby.current?.settings.saved_deck_uid ?? null);
	const activeMods = $derived(storeLobby.current?.settings.active_mods ?? []);
	const isInline = $derived(savedUid === null);

	let scope = $state<DeckScope>("own");
	let pendingAction = $state<{ kind: "select"; id: number } | null>(null);
	let actionFailure = $state<SettingsUpdateResult | null>(null);
	let inlineOpen = $state(false);
	let saveOpen = $state(false);
	let savedName = $state<string | null>(null);

	// INFO: the picker keeps its own rows so it never replaces the Browse page.
	let lobbyDecks = $state<DeckRow[]>([]);
	let listStatus = $state<DeckListStatus>("idle");
	let listFailure = $state<DeckFailure | null>(null);

	const visible = $derived(lobbyDecks.filter((row) => deckInScope(row, scope)));

	async function loadDecks(): Promise<void> {
		listStatus = "loading";
		listFailure = null;
		const result = await storeDecks.loadAllDecks();
		if (result.ok) {
			lobbyDecks = result.data;
			listStatus = "ready";
			return;
		}
		listFailure = result;
		listStatus =
			result.code === "unavailable"
				? "unavailable"
				: result.code === "unauthorised"
					? "unauthorized"
					: result.code === "guest"
						? "guest"
						: "error";
	}

	// INFO: deck lists need an account, so a signed-out viewer is never asked
	//       for one and sees the sign-in state instead of a loading line.
	onMount(() => {
		if (signedIn) void loadDecks();
	});

	function signIn(): void {
		storeNavigation.gotoAuth("login");
	}

	function scopeLabel(value: DeckScope): string {
		if (value === "friends") return m.decks_scope_friends({}, { locale });
		if (value === "public") return m.decks_scope_public({}, { locale });
		return m.decks_scope_own({}, { locale });
	}

	function scopeCount(value: DeckScope): number {
		return lobbyDecks.filter((row) => deckInScope(row, value)).length;
	}

	function stateText(): string {
		if (savedUid === null) return m.decks_lobby_state_inline({}, { locale });
		if (deck?.name) return m.decks_lobby_state_saved({ name: deck.name }, { locale });
		return m.decks_lobby_state_saved_id({ id: savedUid }, { locale });
	}

	function failureTitle(value: SettingsUpdateResult): string {
		if (value.code === "sign_in_required") return m.decks_lobby_error_signin({}, { locale });
		if (value.code === "match_already_started") return m.decks_lobby_error_locked({}, { locale });
		if (value.code === "not_host") return m.decks_lobby_error_not_host({}, { locale });
		if (value.code === "lobby_not_found") return m.decks_lobby_error_not_found({}, { locale });
		if (value.code === "invalid_payload") return m.decks_lobby_error_invalid({}, { locale });
		return m.decks_lobby_error_generic({}, { locale });
	}

	async function select(row: DeckRow): Promise<void> {
		if (!isHost || locked || pendingAction !== null || !row.availability.ok) return;
		pendingAction = { kind: "select", id: row.deck_id };
		actionFailure = null;
		savedName = null;
		const result = await storeLobby.selectDeck(row.deck_id);
		pendingAction = null;
		if (!result.ok) actionFailure = result;
	}

	function applyInline(payload: DeckInlinePayload): Promise<SettingsUpdateResult> {
		savedName = null;
		return storeLobby.applyDeck(payload);
	}

	function inlineApplied(): void {
		inlineOpen = false;
	}

	function saved(name: string): void {
		savedName = name;
	}

	function retryList(): void {
		void loadDecks();
	}
</script>

<div class="lobby-deck">
	{#if !signedIn}
		<div class="lobby-deck-signin pixel-bordered" role="status">
			<p class="lobby-deck-signin-title">{m.decks_lobby_signin_title({}, { locale })}</p>
			<p class="lobby-deck-signin-body font-tiny">
				{m.decks_lobby_signin_body({}, { locale })}
			</p>
			<button type="button" class="btn-secondary" onclick={signIn}>
				{m.decks_sign_in({}, { locale })}
			</button>
		</div>
	{:else}
		<div class="lobby-deck-state">
			<p class="lobby-deck-state-text" role="status">{stateText()}</p>
			<span class="lobby-deck-state-badge pixel-bordered" data-inline={isInline}>
				{isInline
					? m.decks_lobby_state_inline({}, { locale })
					: m.decks_lobby_state_saved_badge({}, { locale })}
			</span>
		</div>

		{#if !isHost}
			<p class="lobby-deck-note font-tiny">{m.decks_lobby_host_chooses({}, { locale })}</p>
		{/if}

		{#if locked}
			<p class="lobby-deck-note font-tiny" role="status">
				{m.decks_lobby_locked_note({}, { locale })}
			</p>
		{/if}

		{#if actionFailure}
			<div class="lobby-deck-error pixel-bordered" role="alert">
				<p class="lobby-deck-error-title">{failureTitle(actionFailure)}</p>
				{#if actionFailure.detail}
					<p class="lobby-deck-error-detail font-tiny">{actionFailure.detail}</p>
				{/if}
			</div>
		{/if}

		{#if savedName !== null}
			<p class="lobby-deck-ok font-tiny" role="status">
				{m.decks_lobby_save_done({ name: savedName }, { locale })}
			</p>
		{/if}

		<div class="lobby-deck-tabs" role="tablist" aria-label={m.decks_scope_label({}, { locale })}>
			{#each SCOPES as value (value)}
				<button
					type="button"
					role="tab"
					class="lobby-deck-tab pixel-bordered"
					aria-selected={scope === value}
					onclick={() => (scope = value)}
				>
					{scopeLabel(value)}
					<span class="lobby-deck-tab-count">{scopeCount(value)}</span>
				</button>
			{/each}
		</div>

		{#if listStatus === "loading" || listStatus === "idle"}
			<p class="lobby-deck-note font-tiny">{m.decks_loading({}, { locale })}</p>
		{:else if listStatus === "unavailable"}
			<p class="lobby-deck-note font-tiny">{m.decks_unavailable_body({}, { locale })}</p>
		{:else if listStatus === "guest" || listStatus === "unauthorized"}
			<p class="lobby-deck-note font-tiny">{m.decks_lobby_signin_title({}, { locale })}</p>
		{:else if listStatus === "error"}
			<div class="lobby-deck-error pixel-bordered" role="alert">
				<p class="lobby-deck-error-title">{m.decks_error({}, { locale })}</p>
				{#if listFailure?.detail}
					<p class="lobby-deck-error-detail font-tiny">{listFailure.detail}</p>
				{/if}
				<button type="button" class="btn-secondary" onclick={retryList}>
					{m.decks_retry({}, { locale })}
				</button>
			</div>
		{:else if visible.length === 0}
			<p class="lobby-deck-note font-tiny">{m.decks_lobby_no_decks({}, { locale })}</p>
		{:else}
			<ul class="lobby-deck-list" aria-label={m.decks_list_label({}, { locale })}>
				{#each visible as row (row.deck_id)}
					{@const inUse = savedUid === row.deck_id}
					{@const selecting = pendingAction?.kind === "select" && pendingAction.id === row.deck_id}
					<li>
						<button
							type="button"
							class="lobby-deck-row pixel-bordered"
							aria-pressed={inUse}
							disabled={!isHost || locked || pendingAction !== null || !row.availability.ok}
							aria-busy={selecting}
							onclick={() => select(row)}
						>
							<span class="lobby-deck-row-head">
								<span class="lobby-deck-row-name">{row.name}</span>
								{#if inUse}
									<span class="lobby-deck-row-in-use">
										{m.decks_lobby_in_use({}, { locale })}
									</span>
								{/if}
								<DeckVisibilityBadge visibility={row.visibility} />
								<DeckAvailabilityBadge availability={row.availability} />
							</span>
							<span class="lobby-deck-row-meta font-tiny">
								{m.decks_row_owner({ owner: row.owner }, { locale })} ·
								{m.decks_row_base({ base: row.base_deck }, { locale })}
							</span>
							{#if !row.availability.ok}
								<span class="lobby-deck-row-missing font-tiny">
									{row.availability.missing_mods.join(", ")}
								</span>
							{/if}
							{#if selecting}
								<span class="lobby-deck-row-pending font-tiny">
									{m.decks_lobby_selecting({}, { locale })}
								</span>
							{/if}
						</button>
					</li>
				{/each}
			</ul>
		{/if}

		<div class="lobby-deck-actions">
			{#if isHost}
				<button
					type="button"
					class="btn-secondary"
					aria-expanded={inlineOpen}
					disabled={locked}
					onclick={() => (inlineOpen = !inlineOpen)}
				>
					{inlineOpen
						? m.decks_lobby_inline_back({}, { locale })
						: m.decks_lobby_inline_open({}, { locale })}
				</button>
			{/if}
			<button
				type="button"
				class="btn-secondary"
				disabled={locked}
				onclick={() => (saveOpen = true)}
			>
				{m.decks_lobby_save({}, { locale })}
			</button>
		</div>

		{#if isHost && inlineOpen && !locked}
			<DeckEditor
				mode="inline"
				snapshot={deck ?? null}
				{activeMods}
				onback={() => (inlineOpen = false)}
				onapply={applyInline}
				onapplied={inlineApplied}
			/>
		{/if}
	{/if}
</div>

<LobbySaveDeckDialog bind:open={saveOpen} ondone={saved} />

<style>
	.lobby-deck {
		display: flex;
		flex-direction: column;
		gap: 12px;
		width: 100%;
		min-width: 0;
	}

	.lobby-deck-state {
		display: flex;
		flex-wrap: wrap;
		align-items: center;
		gap: 8px;
	}

	.lobby-deck-state-text {
		margin: 0;
		font-size: 13px;
		color: var(--text);
		overflow-wrap: anywhere;
	}

	.lobby-deck-state-badge {
		padding: 1px 6px;
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 0.62rem;
		letter-spacing: 0.06em;
		text-transform: uppercase;
		--pc-fill: var(--surface-deep);
		--pc-border: var(--gold);
		color: var(--gold);
	}

	.lobby-deck-state-badge[data-inline="true"] {
		--pc-border: var(--border);
		color: var(--text);
	}

	.lobby-deck-signin {
		display: flex;
		flex-direction: column;
		align-items: flex-start;
		gap: 8px;
		padding: 12px 14px;
		--pc-fill: var(--surface-deep);
		--pc-border: var(--border);
	}

	.lobby-deck-signin-title {
		margin: 0;
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 0.85rem;
		letter-spacing: 0.04em;
		text-transform: uppercase;
		color: var(--text-h);
	}

	.lobby-deck-signin-body {
		margin: 0;
		color: var(--text);
	}

	.lobby-deck-note,
	.lobby-deck-ok {
		margin: 0;
		font-size: 13px;
		color: var(--text);
	}

	.lobby-deck-ok {
		color: var(--success);
	}

	.lobby-deck-error {
		display: flex;
		flex-direction: column;
		align-items: flex-start;
		gap: 4px;
		padding: 8px 12px;
		--pc-fill: var(--surface-deep);
		--pc-border: var(--danger);
	}

	.lobby-deck-error-title {
		margin: 0;
		font-size: 13px;
		font-weight: 700;
		color: var(--danger);
	}

	.lobby-deck-error-detail {
		margin: 0;
		color: var(--text);
		overflow-wrap: anywhere;
	}

	.lobby-deck-tabs {
		display: flex;
		flex-wrap: wrap;
		gap: 8px;
	}

	.lobby-deck-tab {
		display: inline-flex;
		align-items: center;
		gap: 6px;
		min-height: 40px;
		padding: 0 10px;
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 0.75rem;
		letter-spacing: 0.06em;
		text-transform: uppercase;
		color: var(--text);
		cursor: pointer;
		--pc-fill: var(--surface-deep);
		--pc-border: var(--border);
	}

	.lobby-deck-tab[aria-selected="true"] {
		color: var(--accent);
		--pc-border: var(--accent);
	}

	.lobby-deck-tab-count {
		font-family: var(--micro);
		font-size: 0.68rem;
		color: var(--text);
	}

	.lobby-deck-list {
		display: flex;
		flex-direction: column;
		gap: 8px;
		margin: 0;
		padding: 0;
		list-style: none;
	}

	.lobby-deck-row {
		display: flex;
		flex-direction: column;
		gap: 4px;
		width: 100%;
		padding: 8px 10px;
		text-align: left;
		color: var(--text);
		background: transparent;
		cursor: pointer;
		--pc-fill: var(--surface-deep);
		--pc-border: var(--border);
	}

	.lobby-deck-row:hover:not(:disabled),
	.lobby-deck-row:focus-visible {
		--pc-border: var(--accent);
	}

	.lobby-deck-row[aria-pressed="true"] {
		--pc-border: var(--gold);
	}

	.lobby-deck-row:disabled {
		opacity: 0.72;
		cursor: not-allowed;
	}

	.lobby-deck-row-head {
		display: flex;
		flex-wrap: wrap;
		align-items: center;
		gap: 8px;
	}

	.lobby-deck-row-name {
		font-family: var(--pypx);
		font-weight: 800;
		color: var(--text-h);
		overflow-wrap: anywhere;
	}

	.lobby-deck-row-in-use,
	.lobby-deck-row-pending {
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 0.62rem;
		letter-spacing: 0.06em;
		text-transform: uppercase;
		color: var(--gold);
	}

	.lobby-deck-row-meta,
	.lobby-deck-row-missing {
		overflow-wrap: anywhere;
	}

	.lobby-deck-row-missing {
		color: var(--danger);
	}

	.lobby-deck-actions {
		display: flex;
		flex-wrap: wrap;
		align-items: center;
		gap: 8px;
	}
</style>
