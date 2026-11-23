<!-- The Decks browse screen: Own, Friends and Public tabs, a name search, a
     visibility filter, the caller's slot counter and the code entry. Every
     row shows the deck's owner, base deck, mods and availability. -->
<script lang="ts">
	import { storeI18n } from "$stores/i18n.svelte";
	import { storeNavigation } from "$stores/navigation.svelte";
	import * as m from "$lib/paraglide/messages.js";
	import DeckPanel from "$components/decks/DeckPanel.svelte";
	import DeckRowTile from "$components/decks/DeckRowTile.svelte";
	import {
		deckInScope,
		emptyDeckFilter,
		filterDecks,
		isShareCodeShape,
		normalizeDeckCode,
		type DeckFilter,
		type DeckScope
	} from "$lib/decks/decksFormat";
	import type {
		DeckFailure,
		DeckListStatus,
		DeckRow,
		DeckSlots,
		DeckSlotsStatus,
		DeckVisibility
	} from "$stores/decksStore.svelte";

	let {
		decks,
		status,
		failure,
		slots,
		slotsStatus,
		isGuest,
		onretry,
		onunlock,
		onopen,
		onopencode,
		oncreate
	}: {
		decks: DeckRow[];
		status: DeckListStatus;
		failure: DeckFailure | null;
		slots: DeckSlots | null;
		slotsStatus: DeckSlotsStatus;
		isGuest: boolean;
		onretry: () => void;
		onunlock: () => void;
		onopen: (deckId: number) => void;
		onopencode: (code: string) => void;
		oncreate: () => void;
	} = $props();

	const locale = $derived(storeI18n.locale);
	const SCOPES: DeckScope[] = ["own", "friends", "public"];
	const VISIBILITIES: DeckVisibility[] = ["private", "friends", "public"];

	let filter = $state<DeckFilter>(emptyDeckFilter());
	let codeInput = $state("");
	let codeError = $state(false);

	const scoped = $derived(decks.filter((deck) => deckInScope(deck, filter.scope)));
	const visible = $derived(filterDecks(decks, filter));
	const filtered = $derived(filter.query.trim() !== "" || filter.visibility !== "all");

	function scopeLabel(scope: DeckScope): string {
		if (scope === "friends") return m.decks_scope_friends({}, { locale });
		if (scope === "public") return m.decks_scope_public({}, { locale });
		return m.decks_scope_own({}, { locale });
	}

	function scopeCount(scope: DeckScope): number {
		return decks.filter((deck) => deckInScope(deck, scope)).length;
	}

	function visibilityLabel(value: DeckVisibility): string {
		if (value === "public") return m.decks_visibility_public({}, { locale });
		if (value === "friends") return m.decks_visibility_friends({}, { locale });
		return m.decks_visibility_private({}, { locale });
	}

	function emptyTitle(): string {
		if (filter.scope === "friends") return m.decks_empty_friends_title({}, { locale });
		if (filter.scope === "public") return m.decks_empty_public_title({}, { locale });
		return m.decks_empty_own_title({}, { locale });
	}

	function emptyBody(): string {
		if (filter.scope === "friends") return m.decks_empty_friends_body({}, { locale });
		if (filter.scope === "public") return m.decks_empty_public_body({}, { locale });
		return m.decks_empty_own_body({}, { locale });
	}

	function openCode(): void {
		const code = normalizeDeckCode(codeInput);
		if (!isShareCodeShape(code)) {
			codeError = true;
			return;
		}
		codeError = false;
		codeInput = "";
		onopencode(code);
	}

	function signIn(): void {
		storeNavigation.gotoAuth("login");
	}

	function register(): void {
		storeNavigation.gotoAuth("register");
	}
</script>

<div class="decks-browse">
	<div class="deck-browse-head">
		<div class="deck-tabs" role="tablist" aria-label={m.decks_scope_label({}, { locale })}>
			{#each SCOPES as scope (scope)}
				<button
					type="button"
					role="tab"
					class="deck-tab pixel-bordered"
					aria-selected={filter.scope === scope}
					onclick={() => (filter.scope = scope)}
				>
					{scopeLabel(scope)}
					<span class="deck-tab-count">{scopeCount(scope)}</span>
				</button>
			{/each}
		</div>
		{#if !isGuest}
			<button type="button" class="btn deck-new" onclick={oncreate}>
				{m.decks_new({}, { locale })}
			</button>
		{/if}
	</div>

	<div class="deck-toolbar" role="search">
		<label class="deck-field" data-area="search">
			<span class="deck-field-label font-tiny">{m.decks_browse_search({}, { locale })}</span>
			<input
				class="deck-control font-tiny"
				type="search"
				bind:value={filter.query}
				placeholder={m.decks_browse_search({}, { locale })}
			/>
		</label>

		<label class="deck-field" data-area="visibility">
			<span class="deck-field-label font-tiny">{m.decks_visibility({}, { locale })}</span>
			<select class="deck-control font-tiny" bind:value={filter.visibility}>
				<option value="all">{m.decks_filter_all({}, { locale })}</option>
				{#each VISIBILITIES as value (value)}
					<option {value}>{visibilityLabel(value)}</option>
				{/each}
			</select>
		</label>
	</div>

	{#if isGuest}
		<div class="deck-guest-row">
			<p class="deck-guest font-tiny">{m.decks_guest_hint({}, { locale })}</p>
			<button type="button" class="btn-secondary" onclick={register}>
				{m.decks_register({}, { locale })}
			</button>
		</div>
	{:else if slotsStatus === "loading" && slots === null}
		<p class="deck-slots-loading font-tiny">{m.decks_slots_loading({}, { locale })}</p>
	{:else if slotsStatus === "error"}
		<div class="deck-slots-error" role="alert">
			<span class="font-tiny">{m.decks_slots_error({}, { locale })}</span>
			<button type="button" class="btn-secondary" onclick={onretry}>
				{m.decks_retry({}, { locale })}
			</button>
		</div>
	{:else if slots}
		<div class="deck-slots pixel-bordered">
			<span class="deck-slots-count">
				{m.decks_slots_used({ used: slots.used, slots: slots.slots }, { locale })}
			</span>
			<span class="deck-slots-max font-tiny">
				{m.decks_slots_max({ max: slots.max_slots }, { locale })}
			</span>
			{#if slots.next_price !== null}
				<button type="button" class="btn-secondary deck-unlock" onclick={onunlock}>
					{m.decks_unlock_button({ slot: slots.slots + 1, price: slots.next_price }, { locale })}
				</button>
			{:else}
				<span class="deck-slots-all font-tiny">
					{m.decks_slots_all({ max: slots.max_slots }, { locale })}
				</span>
			{/if}
		</div>
	{:else if slotsStatus === "guest"}
		<p class="deck-guest font-tiny">{m.decks_slots_guest({}, { locale })}</p>
	{/if}

	<form
		class="deck-code"
		onsubmit={(event) => {
			event.preventDefault();
			openCode();
		}}
	>
		<label class="deck-field">
			<span class="deck-field-label font-tiny">{m.decks_code_label({}, { locale })}</span>
			<input
				class="deck-control font-tiny"
				type="text"
				maxlength="8"
				autocapitalize="characters"
				spellcheck="false"
				bind:value={codeInput}
				placeholder={m.decks_code_placeholder({}, { locale })}
				oninput={() => (codeError = false)}
			/>
		</label>
		<button type="submit" class="btn-secondary deck-code-open">
			{m.decks_code_open({}, { locale })}
		</button>
		{#if codeError}
			<p class="deck-code-invalid font-tiny" role="alert">
				{m.decks_code_invalid({}, { locale })}
			</p>
		{/if}
	</form>

	{#if status === "loading"}
		<DeckPanel title={m.decks_loading({}, { locale })}>
			<div class="deck-loading-bar" aria-hidden="true"></div>
		</DeckPanel>
	{:else if status === "unavailable"}
		<DeckPanel
			title={m.decks_unavailable_title({}, { locale })}
			body={m.decks_unavailable_body({}, { locale })}
		/>
	{:else if status === "unauthorized" || status === "guest"}
		{@render stateWithAction(
			m.decks_unauthorized_title({}, { locale }),
			m.decks_unauthorized_body({}, { locale }),
			m.decks_sign_in({}, { locale }),
			signIn
		)}
	{:else if status === "error"}
		<DeckPanel title={m.decks_error({}, { locale })} body={failure?.detail ?? ""} tone="danger">
			{#snippet action()}
				<button type="button" class="btn-secondary" onclick={onretry}>
					{m.decks_retry({}, { locale })}
				</button>
			{/snippet}
		</DeckPanel>
	{:else if scoped.length === 0}
		<DeckPanel title={emptyTitle()} body={emptyBody()} />
	{:else if visible.length === 0}
		<DeckPanel title={m.decks_no_results({}, { locale })}>
			{#snippet action()}
				<button
					type="button"
					class="btn-secondary"
					onclick={() => {
						filter.query = "";
						filter.visibility = "all";
					}}
				>
					{m.decks_clear_filters({}, { locale })}
				</button>
			{/snippet}
		</DeckPanel>
	{:else}
		<ul class="deck-list" aria-label={m.decks_list_label({}, { locale })}>
			{#each visible as deck (deck.deck_id)}
				<li>
					<DeckRowTile {deck} {onopen} />
				</li>
			{/each}
		</ul>

		{#if filtered && visible.length > 0}
			<p class="deck-count font-tiny" aria-live="polite">
				{m.decks_result_count({ count: visible.length }, { locale })}
			</p>
		{/if}
	{/if}
</div>

{#snippet stateWithAction(title: string, body: string, label: string, onaction: () => void)}
	<DeckPanel {title} {body}>
		{#snippet action()}
			<button type="button" class="btn" onclick={onaction}>{label}</button>
		{/snippet}
	</DeckPanel>
{/snippet}

<style>
	.decks-browse {
		display: flex;
		flex-direction: column;
		gap: 1rem;
	}

	.deck-browse-head {
		display: flex;
		flex-wrap: wrap;
		align-items: center;
		justify-content: space-between;
		gap: var(--space-2);
	}

	.deck-new {
		min-height: 44px;
	}

	.deck-tabs {
		display: flex;
		flex-wrap: wrap;
		gap: var(--space-2);
	}

	.deck-tab {
		display: inline-flex;
		align-items: center;
		gap: var(--space-2);
		min-height: 44px;
		padding: 0 var(--space-3);
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 0.8rem;
		letter-spacing: 0.06em;
		text-transform: uppercase;
		color: var(--text);
		cursor: pointer;
		--pc-fill: var(--surface-deep);
		--pc-border: var(--border);
	}

	.deck-tab:hover,
	.deck-tab:focus-visible {
		color: var(--text-h);
		--pc-border: var(--accent);
	}

	.deck-tab[aria-selected="true"] {
		color: var(--accent);
		--pc-border: var(--accent);
	}

	.deck-tab-count {
		font-family: var(--micro);
		font-size: 0.7rem;
		color: var(--text);
	}

	.deck-tab[aria-selected="true"] .deck-tab-count {
		color: var(--accent);
	}

	.deck-toolbar {
		display: grid;
		grid-template-columns: minmax(0, 1.6fr) minmax(0, 1fr);
		align-items: end;
		gap: 0.5rem 0.75rem;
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
		padding: 0.35rem 0.45rem;
		border: 1px solid var(--surface-deep);
		border-radius: 0;
		background: var(--surface);
		color: var(--text-h);
	}

	.deck-guest-row {
		display: flex;
		flex-wrap: wrap;
		align-items: center;
		gap: var(--space-2) var(--space-3);
	}

	.deck-guest,
	.deck-slots-loading {
		margin: 0;
		color: var(--text);
	}

	.deck-slots {
		display: flex;
		flex-wrap: wrap;
		align-items: center;
		gap: var(--space-2) var(--space-3);
		padding: var(--space-2) var(--space-3);
		--pc-fill: var(--surface-deep);
		--pc-border: var(--border);
	}

	.deck-slots-count {
		font-family: var(--pypx);
		font-weight: 800;
		color: var(--text-h);
	}

	.deck-slots-max,
	.deck-slots-all {
		color: var(--text);
	}

	.deck-unlock {
		margin-left: auto;
		min-height: 44px;
	}

	.deck-slots-error {
		display: flex;
		flex-wrap: wrap;
		align-items: center;
		gap: var(--space-2);
		color: var(--danger);
	}

	.deck-code {
		display: grid;
		grid-template-columns: minmax(0, 1fr) auto;
		align-items: end;
		gap: 0.5rem 0.75rem;
	}

	.deck-code-open {
		min-height: 44px;
	}

	.deck-code-invalid {
		grid-column: 1 / -1;
		margin: 0;
		color: var(--danger);
	}

	.deck-list {
		display: flex;
		flex-direction: column;
		gap: 0.5rem;
		margin: 0;
		padding: 0;
		list-style: none;
	}

	.deck-count {
		margin: 0;
		color: var(--text);
	}

	.deck-loading-bar {
		width: 100%;
		height: 6px;
		background: repeating-linear-gradient(90deg, var(--accent) 0 8px, var(--surface) 8px 16px);
		animation: deck-loading 1s steps(8, end) infinite;
	}

	@keyframes deck-loading {
		to {
			background-position: 16px 0;
		}
	}

	@media (prefers-reduced-motion: reduce) {
		.deck-loading-bar {
			animation: none;
		}
	}
</style>
