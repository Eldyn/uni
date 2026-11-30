<!-- One deck: every list field, its mods and overrides, the availability the
     server reports, the copy action, and the owner's edit, delete and share
     actions. A deck the caller cannot see is a plain not-found state. -->
<script lang="ts">
	import { storeI18n } from "$stores/i18n.svelte";
	import { storeAuth } from "$stores/auth.svelte";
	import { storeNavigation } from "$stores/navigation.svelte";
	import * as m from "$lib/paraglide/messages.js";
	import DeckAvailabilityBadge from "$components/decks/DeckAvailabilityBadge.svelte";
	import DeckDeleteDialog from "$components/decks/DeckDeleteDialog.svelte";
	import DeckPanel from "$components/decks/DeckPanel.svelte";
	import DeckShareDialog from "$components/decks/DeckShareDialog.svelte";
	import DeckVisibilityBadge from "$components/decks/DeckVisibilityBadge.svelte";
	import { formatDeckTime, overrideCounts } from "$lib/decks/decksFormat";
	import { findBaseDeck, resolvedCardTotal } from "$lib/decks/deckEditor";
	import { storeDecks, type DeckFailure, type DeckRow } from "$stores/decksStore.svelte";

	let {
		deckId = null,
		shareCode = null,
		onback,
		onedit,
		ondeleted,
		oncopied
	}: {
		deckId?: number | null;
		shareCode?: string | null;
		onback: () => void;
		onedit: (deckId: number) => void;
		ondeleted: () => void;
		oncopied: (deckId: number) => void;
	} = $props();

	const locale = $derived(storeI18n.locale);

	type DetailStatus =
		"loading" | "ready" | "error" | "unavailable" | "not_found" | "guest" | "unauthorized";

	let deck = $state<DeckRow | null>(null);
	let status = $state<DetailStatus>("loading");
	let copyPending = $state(false);
	let copyFailure = $state<DeckFailure | null>(null);
	let deleteOpen = $state(false);
	let shareOpen = $state(false);
	let cardTotal = $state<number | null>(null);
	let cardLimit = $state<number | null>(null);

	const overrides = $derived(deck === null ? { cards: 0, settings: 0 } : overrideCounts(deck));
	const overLimit = $derived(cardTotal !== null && cardLimit !== null && cardTotal > cardLimit);

	function failureStatus(value: DeckFailure): DetailStatus {
		if (value.code === "unavailable") return "unavailable";
		if (value.code === "not_found") return "not_found";
		if (value.code === "guest" || value.code === "forbidden") return "guest";
		if (value.code === "unauthorised") return "unauthorized";
		return "error";
	}

	/** Counts loads so only the newest one may write the deck state. */
	let loadTicket = 0;

	async function load(keepVisible = false): Promise<void> {
		// INFO: read no state that `load` writes here. The effect tracks every
		//       synchronous read, so reading `deck` would reload forever.
		// BUG: a refresh behind an open dialog must not show "loading". That
		//      unmounts the dialog, and its remount mints another share code.
		const ticket = ++loadTicket;
		if (!keepVisible) {
			status = "loading";
			cardTotal = null;
			cardLimit = null;
		}
		const result =
			shareCode !== null
				? await storeDecks.getDeckByCode(shareCode)
				: deckId !== null
					? await storeDecks.getDeck(deckId)
					: { ok: false as const, code: "not_found" as const, detail: "" };
		if (ticket !== loadTicket) return;
		if (result.ok) {
			const [bases, slots] = await Promise.all([
				storeDecks.loadBaseDecks(),
				storeDecks.loadSlots()
			]);
			if (ticket !== loadTicket) return;
			const base = bases.ok ? findBaseDeck(bases.data, result.data.base_deck) : null;
			cardTotal = resolvedCardTotal(base, result.data.overrides.cards);
			cardLimit = slots.ok ? slots.data.card_limit : null;
			deck = result.data;
			status = "ready";
			return;
		}
		deck = null;
		status = failureStatus(result);
	}

	/** `used / limit` when both are known, `used` without a limit, or a dash. */
	function cardTotalText(): string {
		if (cardTotal === null) return m.decks_cards_unknown({}, { locale });
		if (cardLimit === null) return m.decks_cards_used({ used: cardTotal }, { locale });
		return m.decks_cards_usage({ used: cardTotal, limit: cardLimit }, { locale });
	}

	$effect(() => {
		// INFO: the id and code are read here, so opening another deck reloads.
		void deckId;
		void shareCode;
		void load();
	});

	function canCopy(): boolean {
		return !storeAuth.isGuest && deck !== null && deck.availability.ok;
	}

	function copyDisabledReason(): string {
		if (storeAuth.isGuest) return m.decks_copy_guest({}, { locale });
		return m.decks_missing_mods_body({}, { locale });
	}

	async function copy(): Promise<void> {
		if (deck === null || copyPending || !canCopy()) return;
		copyPending = true;
		copyFailure = null;
		const result =
			shareCode !== null
				? await storeDecks.copySharedDeck(shareCode)
				: await storeDecks.copyDeck(deck.deck_id);
		copyPending = false;
		if (result.ok) {
			oncopied(result.data.deck_id);
			return;
		}
		copyFailure = result;
		if (result.code === "not_found") status = "not_found";
	}

	function copyFailureText(): string {
		if (copyFailure === null) return "";
		if (copyFailure.code === "slots_full") return m.decks_copy_slots_full({}, { locale });
		if (copyFailure.code === "missing_mods") return m.decks_missing_mods_body({}, { locale });
		if (copyFailure.code === "guest") return m.decks_copy_guest({}, { locale });
		return m.decks_copy_failed({}, { locale });
	}

	function signIn(): void {
		storeNavigation.gotoAuth("login");
	}

	// INFO: the browse list reloads its own page when the screen returns to it,
	//       so a share change only has to reload this deck.
	function shareChanged(): void {
		void load(true);
	}
</script>

<div class="deck-detail">
	<button type="button" class="deck-back font-tiny" onclick={onback}>
		<i class="pia pixelart-icons-font-arrow-left" aria-hidden="true"></i>
		{m.decks_back_browse({}, { locale })}
	</button>

	{#if status === "loading"}
		<DeckPanel title={m.decks_loading({}, { locale })} />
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
		>
			{#snippet action()}
				<button type="button" class="btn" onclick={signIn}>
					{m.decks_sign_in({}, { locale })}
				</button>
			{/snippet}
		</DeckPanel>
	{:else if status === "error"}
		<DeckPanel title={m.decks_error({}, { locale })} tone="danger">
			{#snippet action()}
				<button type="button" class="btn-secondary" onclick={load}>
					{m.decks_retry({}, { locale })}
				</button>
			{/snippet}
		</DeckPanel>
	{:else if deck}
		<header class="deck-detail-head">
			<div class="deck-detail-title">
				<h2>{deck.name}</h2>
				<div class="deck-detail-badges">
					{#if deck.owned}
						<span class="deck-own pixel-bordered">{m.decks_badge_mine({}, { locale })}</span>
					{/if}
					{#if deck.shared}
						<span class="deck-shared pixel-bordered">{m.decks_badge_shared({}, { locale })}</span>
					{/if}
					<DeckVisibilityBadge visibility={deck.visibility} />
					<DeckAvailabilityBadge availability={deck.availability} />
				</div>
			</div>

			<div class="deck-detail-actions">
				<button
					type="button"
					class="btn"
					disabled={!canCopy() || copyPending}
					aria-busy={copyPending}
					title={canCopy() ? undefined : copyDisabledReason()}
					onclick={copy}
				>
					{copyPending ? m.decks_copying({}, { locale }) : m.decks_copy({}, { locale })}
				</button>
				{#if deck.owned}
					<button type="button" class="btn-secondary" onclick={() => onedit(deck.deck_id)}>
						{m.decks_edit({}, { locale })}
					</button>
					<button type="button" class="btn-secondary" onclick={() => (shareOpen = true)}>
						{m.decks_share({}, { locale })}
					</button>
					<button type="button" class="btn-danger" onclick={() => (deleteOpen = true)}>
						{m.decks_delete({}, { locale })}
					</button>
				{/if}
			</div>
		</header>

		{#if storeAuth.isGuest}
			<p class="deck-detail-hint font-tiny">{m.decks_copy_guest({}, { locale })}</p>
		{/if}

		{#if copyFailure}
			<div class="deck-detail-error" role="alert">
				<p class="deck-detail-error-line">{copyFailureText()}</p>
				{#if copyFailure.missing_mods && copyFailure.missing_mods.length > 0}
					<ul class="deck-missing-list">
						{#each copyFailure.missing_mods as modId (modId)}
							<li class="deck-missing pixel-bordered">
								<span class="deck-missing-id">{modId}</span>
								<span class="deck-missing-needs">{m.decks_missing_mods_needs({}, { locale })}</span>
							</li>
						{/each}
					</ul>
				{/if}
			</div>
		{/if}

		<div class="deck-detail-body">
			<div class="deck-detail-side">
				<p class="deck-detail-description">
					{deck.description.trim() === ""
						? m.decks_no_description({}, { locale })
						: deck.description}
				</p>

				<dl class="deck-facts">
					<div class="deck-fact">
						<dt>{m.decks_field_owner({}, { locale })}</dt>
						<dd>{deck.owner}</dd>
					</div>
					<div class="deck-fact">
						<dt>{m.decks_visibility({}, { locale })}</dt>
						<dd><DeckVisibilityBadge visibility={deck.visibility} /></dd>
					</div>
					<div class="deck-fact">
						<dt>{m.decks_field_base_deck({}, { locale })}</dt>
						<dd>{deck.base_deck}</dd>
					</div>
					<div class="deck-fact">
						<dt>{m.decks_field_created({}, { locale })}</dt>
						<dd>{formatDeckTime(deck.created_s, locale)}</dd>
					</div>
					<div class="deck-fact">
						<dt>{m.decks_field_updated({}, { locale })}</dt>
						<dd>{formatDeckTime(deck.updated_s, locale)}</dd>
					</div>
					{#if deck.copy_of !== null}
						<div class="deck-fact">
							<dt>{m.decks_field_copy_of({}, { locale })}</dt>
							<dd>{m.decks_copy_of_value({ id: deck.copy_of }, { locale })}</dd>
						</div>
					{/if}
					<div class="deck-fact">
						<dt>{m.decks_field_overrides({}, { locale })}</dt>
						<dd>
							{overrides.cards === 0 && overrides.settings === 0
								? m.decks_no_overrides({}, { locale })
								: m.decks_overrides_summary(
										{ cards: overrides.cards, settings: overrides.settings },
										{ locale }
									)}
						</dd>
					</div>
					<div class="deck-fact">
						<dt>{m.decks_field_cards_total({}, { locale })}</dt>
						<dd
							class="deck-card-total"
							data-over-limit={overLimit}
							title={overLimit && cardLimit !== null
								? m.decks_cards_over_limit({ limit: cardLimit }, { locale })
								: undefined}
						>
							{cardTotalText()}
						</dd>
					</div>
				</dl>

				{#if overLimit && cardLimit !== null}
					<p class="deck-detail-error" role="alert">
						{m.decks_cards_over_limit({ limit: cardLimit }, { locale })}
					</p>
				{/if}
			</div>
			<div class="deck-detail-main">
				<section class="deck-section">
					<h3>{m.decks_field_mods({}, { locale })}</h3>
					{#if deck.mods.length === 0}
						<p class="deck-muted font-tiny">{m.decks_no_mods({}, { locale })}</p>
					{:else}
						<ul class="deck-mod-list">
							{#each deck.mods as modId (modId)}
								<li class="deck-mod pixel-bordered">{modId}</li>
							{/each}
						</ul>
					{/if}
				</section>

				<section class="deck-section">
					<h3>{m.decks_missing_mods_title({}, { locale })}</h3>
					{#if deck.availability.ok}
						<p class="deck-muted font-tiny">{m.decks_mods_available({}, { locale })}</p>
					{:else}
						<p class="deck-missing-body font-tiny">{m.decks_missing_mods_body({}, { locale })}</p>
						<ul class="deck-missing-list">
							{#each deck.availability.missing_mods as modId (modId)}
								<li class="deck-missing pixel-bordered">
									<span class="deck-missing-id">{modId}</span>
									<span class="deck-missing-needs"
										>{m.decks_missing_mods_needs({}, { locale })}</span
									>
								</li>
							{/each}
						</ul>
					{/if}
				</section>
			</div>
		</div>

		{#if deck.owned}
			<DeckDeleteDialog
				bind:open={deleteOpen}
				deckId={deck.deck_id}
				deckName={deck.name}
				{ondeleted}
			/>
			<DeckShareDialog
				bind:open={shareOpen}
				deckId={deck.deck_id}
				deckName={deck.name}
				shared={deck.shared}
				onchanged={shareChanged}
			/>
		{/if}
	{/if}
</div>

<style>
	.deck-detail {
		display: flex;
		flex-direction: column;
		gap: 1rem;
	}

	.deck-detail-body,
	.deck-detail-side,
	.deck-detail-main {
		display: flex;
		flex-direction: column;
		gap: 1rem;
		min-width: 0;
	}

	/* Desktop: facts keep a readable side column, the mod sections take the
	   rest, so a wide viewport is used instead of leaving the right empty. */
	@media (min-width: 1024px) {
		.deck-detail-body {
			display: grid;
			grid-template-columns: minmax(16rem, 24rem) minmax(0, 1fr);
			align-items: start;
			gap: 1.5rem;
		}

		.deck-facts {
			grid-template-columns: 1fr;
		}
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

	.deck-detail-head {
		display: flex;
		flex-wrap: wrap;
		align-items: flex-start;
		justify-content: space-between;
		gap: var(--space-3);
	}

	.deck-detail-title h2 {
		margin: 0 0 var(--space-2);
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 1.35rem;
		letter-spacing: 0.04em;
		overflow-wrap: anywhere;
		color: var(--text-h);
	}

	.deck-detail-badges {
		display: flex;
		flex-wrap: wrap;
		gap: var(--space-2);
	}

	.deck-own,
	.deck-shared {
		display: inline-flex;
		align-items: center;
		padding: 1px calc(var(--space-2) + 2px);
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 0.62rem;
		line-height: 1.3;
		letter-spacing: 0.06em;
		text-transform: uppercase;
		--pc-fill: var(--surface-deep);
		--pc-border: var(--gold);
		color: var(--gold);
	}

	.deck-detail-actions {
		display: flex;
		flex-wrap: wrap;
		gap: var(--space-2);
	}

	.deck-detail-actions .btn,
	.deck-detail-actions .btn-secondary,
	.deck-detail-actions .btn-danger {
		min-height: 44px;
	}

	.deck-detail-hint,
	.deck-muted,
	.deck-missing-body {
		margin: 0;
		color: var(--text);
	}

	.deck-detail-error {
		display: flex;
		flex-direction: column;
		gap: var(--space-2);
		margin: 0;
		font-family: var(--tiny);
		font-size: var(--text-small);
		color: var(--danger);
	}

	.deck-detail-error-line {
		margin: 0;
	}

	.deck-detail-description {
		margin: 0;
		font-family: var(--tiny);
		font-size: var(--text-small);
		color: var(--text);
		overflow-wrap: anywhere;
	}

	.deck-facts {
		display: grid;
		grid-template-columns: repeat(auto-fit, minmax(10rem, 1fr));
		gap: var(--space-2) var(--space-3);
		margin: 0;
		padding: var(--space-3);
		background: var(--surface-deep);
		border: 2px solid var(--border);
	}

	.deck-fact {
		display: flex;
		flex-direction: column;
		gap: 0.2rem;
		min-width: 0;
	}

	.deck-fact dt {
		font-family: var(--tiny);
		font-size: 0.72rem;
		letter-spacing: 0.06em;
		text-transform: uppercase;
		color: var(--text);
	}

	.deck-fact dd {
		margin: 0;
		font-family: var(--pypx);
		font-weight: 800;
		color: var(--text-h);
		overflow-wrap: anywhere;
	}

	.deck-card-total[data-over-limit="true"] {
		color: var(--danger);
	}

	.deck-section {
		display: flex;
		flex-direction: column;
		gap: var(--space-2);
	}

	.deck-section h3 {
		margin: 0;
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 0.95rem;
		letter-spacing: 0.06em;
		text-transform: uppercase;
		color: var(--text-h);
	}

	.deck-mod-list,
	.deck-missing-list {
		display: flex;
		flex-wrap: wrap;
		gap: var(--space-2);
		margin: 0;
		padding: 0;
		list-style: none;
	}

	.deck-mod,
	.deck-missing {
		padding: 1px calc(var(--space-2) + 2px);
		font-family: var(--tiny);
		font-size: var(--text-small);
		--pc-fill: var(--surface-deep);
		--pc-border: var(--border);
		color: var(--text);
		overflow-wrap: anywhere;
	}

	.deck-missing {
		display: inline-flex;
		flex-direction: column;
		gap: 0.1rem;
		--pc-border: var(--danger);
		color: var(--danger);
	}

	.deck-missing-id {
		font-weight: 700;
	}

	.deck-missing-needs {
		font-size: 0.68rem;
		letter-spacing: 0;
		color: var(--text);
	}
</style>
