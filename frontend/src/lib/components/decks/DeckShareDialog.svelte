<!-- Mint or show a deck's share code, copy the code or the share link, and
     revoke it. A code grants view and copy only; it never lets the holder use
     the deck in a lobby. -->
<script lang="ts">
	import Modal from "$components/common/Modal.svelte";
	import { storeI18n } from "$stores/i18n.svelte";
	import * as m from "$lib/paraglide/messages.js";
	import { shareLinkFor } from "$lib/decks/decksFormat";
	import { storeDecks, type DeckFailure } from "$stores/decksStore.svelte";

	let {
		open = $bindable(false),
		deckId,
		deckName,
		shared,
		onchanged
	}: {
		open?: boolean;
		deckId: number;
		deckName: string;
		shared: boolean;
		onchanged: () => void;
	} = $props();

	const locale = $derived(storeI18n.locale);

	type ShareStatus = "idle" | "loading" | "ready";
	type CopyKind = "code" | "link";

	let status = $state<ShareStatus>("idle");
	let code = $state<string | null>(null);
	let failure = $state<DeckFailure | null>(null);
	let pending = $state<"mint" | "revoke" | null>(null);
	let lastAction = $state<"mint" | "revoke">("mint");
	let revoked = $state(false);
	let copied = $state<CopyKind | null>(null);
	let copyFailed = $state(false);
	let initialised = false;

	const link = $derived(code === null ? "" : shareLinkFor(code));

	/** One initialisation per opening; parent reloads do not mint again. */
	$effect(() => {
		if (!open) {
			initialised = false;
			return;
		}
		if (initialised) return;
		initialised = true;
		status = shared ? "loading" : "idle";
		code = null;
		failure = null;
		pending = null;
		revoked = false;
		copied = null;
		copyFailed = false;
		if (shared) void mint();
	});

	async function mint(): Promise<void> {
		if (pending !== null) return;
		lastAction = "mint";
		pending = "mint";
		failure = null;
		status = "loading";
		const result = await storeDecks.mintShareCode(deckId);
		pending = null;
		if (!result.ok) {
			failure = result;
			status = "idle";
			if (result.code === "not_found") onchanged();
			return;
		}
		code = result.data.share_code;
		status = "ready";
		revoked = false;
		onchanged();
	}

	async function revoke(): Promise<void> {
		if (pending !== null) return;
		lastAction = "revoke";
		pending = "revoke";
		failure = null;
		const result = await storeDecks.revokeShareCode(deckId);
		pending = null;
		if (!result.ok) {
			failure = result;
			return;
		}
		code = null;
		status = "idle";
		revoked = true;
		copied = null;
		onchanged();
	}

	async function copy(kind: CopyKind): Promise<void> {
		const text = kind === "code" ? code : link;
		if (text === null || text === "") return;
		copied = null;
		copyFailed = false;
		try {
			await navigator.clipboard.writeText(text);
			copied = kind;
		} catch {
			copyFailed = true;
		}
	}

	function failureText(): string {
		if (failure === null) return "";
		if (failure.code === "unavailable" || failure.code === "not_found") {
			return m.decks_share_not_available({}, { locale });
		}
		return lastAction === "revoke"
			? m.decks_share_revoke_failed({}, { locale })
			: m.decks_share_mint_failed({}, { locale });
	}
</script>

<Modal
	bind:open
	ariaLabel={m.decks_share_title({}, { locale })}
	contentClass="deck-share-modal"
	dismissible={pending === null}
>
	<h2 class="deck-share-title">{m.decks_share_title({}, { locale })}</h2>
	<p class="deck-share-deck font-tiny">{deckName}</p>
	<p class="deck-share-explain">{m.decks_share_explain({}, { locale })}</p>

	{#if failure}
		<p class="deck-share-error" role="alert">{failureText()}</p>
	{/if}

	{#if revoked}
		<p class="deck-share-revoked" role="status">{m.decks_share_revoked({}, { locale })}</p>
	{/if}

	{#if status === "loading"}
		<p class="deck-share-pending font-tiny" aria-busy="true">
			{m.decks_share_creating({}, { locale })}
		</p>
	{:else if status === "ready" && code !== null}
		<span class="deck-share-label font-tiny">{m.decks_share_code_label({}, { locale })}</span>
		<div class="deck-share-code" data-copy-value={code}>{code}</div>

		<label class="deck-share-field">
			<span class="deck-share-label font-tiny">{m.decks_share_link_label({}, { locale })}</span>
			<input class="deck-share-link font-tiny" type="text" readonly value={link} />
		</label>

		<div class="deck-share-actions">
			<button
				type="button"
				class="btn-secondary"
				disabled={pending !== null}
				onclick={() => copy("code")}
			>
				{m.decks_share_copy_code({}, { locale })}
			</button>
			<button
				type="button"
				class="btn-secondary"
				disabled={pending !== null}
				onclick={() => copy("link")}
			>
				{m.decks_share_copy_link({}, { locale })}
			</button>
			<button
				type="button"
				class="btn-danger"
				disabled={pending !== null}
				aria-busy={pending === "revoke"}
				onclick={revoke}
			>
				{pending === "revoke"
					? m.decks_share_revoking({}, { locale })
					: m.decks_share_revoke({}, { locale })}
			</button>
		</div>

		{#if copied !== null}
			<p class="deck-share-copied font-tiny" role="status">
				{m.decks_share_copied({}, { locale })}
			</p>
		{/if}
		{#if copyFailed}
			<p class="deck-share-error font-tiny" role="alert">
				{m.decks_share_copy_failed({}, { locale })}
			</p>
		{/if}
	{:else}
		<div class="deck-share-actions">
			<button
				type="button"
				class="btn"
				disabled={pending !== null}
				aria-busy={pending === "mint"}
				onclick={mint}
			>
				{pending === "mint"
					? m.decks_share_creating({}, { locale })
					: m.decks_share_create({}, { locale })}
			</button>
		</div>
	{/if}

	<div class="deck-share-footer">
		<button
			type="button"
			class="btn-secondary"
			disabled={pending !== null}
			onclick={() => (open = false)}
		>
			{m.decks_share_close({}, { locale })}
		</button>
	</div>
</Modal>

<style>
	.deck-share-title {
		margin: 0 0 var(--space-2);
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 1.2rem;
		letter-spacing: 0.06em;
		text-transform: uppercase;
		color: var(--text-h);
	}

	.deck-share-deck,
	.deck-share-explain,
	.deck-share-pending,
	.deck-share-copied,
	.deck-share-revoked {
		margin: 0 0 var(--space-3);
		font-family: var(--tiny);
		font-size: var(--text-small);
		color: var(--text);
	}

	.deck-share-deck {
		color: var(--text-h);
		overflow-wrap: anywhere;
	}

	.deck-share-revoked {
		color: var(--gold);
	}

	.deck-share-error {
		margin: 0 0 var(--space-3);
		font-family: var(--tiny);
		font-size: var(--text-small);
		color: var(--danger);
	}

	.deck-share-code {
		margin-bottom: var(--space-3);
		padding: var(--space-3);
		text-align: center;
		font-family: var(--monogram);
		font-size: 1.6rem;
		letter-spacing: 0.25em;
		user-select: all;
		background: var(--surface-deep);
		border: 2px solid var(--accent);
		color: var(--text-h);
	}

	.deck-share-field {
		display: flex;
		flex-direction: column;
		gap: 0.2rem;
		margin-bottom: var(--space-3);
	}

	.deck-share-label {
		color: var(--backdrop-text);
		letter-spacing: 0.06em;
		text-transform: uppercase;
	}

	.deck-share-link {
		width: 100%;
		padding: 0.35rem 0.45rem;
		border: 1px solid var(--surface-deep);
		border-radius: 0;
		background: var(--surface);
		color: var(--text-h);
	}

	.deck-share-actions,
	.deck-share-footer {
		display: flex;
		flex-wrap: wrap;
		gap: var(--space-2);
	}

	.deck-share-footer {
		margin-top: var(--space-3);
	}
</style>
