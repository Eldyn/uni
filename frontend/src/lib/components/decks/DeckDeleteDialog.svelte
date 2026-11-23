<!-- Delete confirmation. It states the consequence the server cannot undo:
     the deck is removed and its slot is freed. -->
<script lang="ts">
	import Modal from "$components/common/Modal.svelte";
	import { storeI18n } from "$stores/i18n.svelte";
	import * as m from "$lib/paraglide/messages.js";
	import { storeDecks, type DeckFailure } from "$stores/decksStore.svelte";

	let {
		open = $bindable(false),
		deckId,
		deckName,
		ondeleted
	}: {
		open?: boolean;
		deckId: number;
		deckName: string;
		ondeleted: () => void;
	} = $props();

	const locale = $derived(storeI18n.locale);
	let pending = $state(false);
	let failure = $state<DeckFailure | null>(null);

	function close(): void {
		if (pending) return;
		open = false;
		failure = null;
	}

	async function confirm(): Promise<void> {
		if (pending) return;
		pending = true;
		failure = null;
		const result = await storeDecks.deleteDeck(deckId);
		pending = false;
		if (result.ok) {
			open = false;
			ondeleted();
			return;
		}
		failure = result;
	}
</script>

<Modal
	bind:open
	onclose={close}
	ariaLabel={m.decks_delete_title({}, { locale })}
	contentClass="deck-delete-modal"
	dismissible={!pending}
>
	<h2 class="deck-delete-title">{m.decks_delete_title({}, { locale })}</h2>
	<p class="deck-delete-body">{m.decks_delete_body({}, { locale })}</p>
	<p class="deck-delete-name font-tiny">{deckName}</p>

	{#if failure}
		<p class="deck-delete-error" role="alert">
			{m.decks_delete_failed({}, { locale })}
			{#if failure.detail}<span> {failure.detail}</span>{/if}
		</p>
	{/if}

	<div class="deck-delete-actions">
		<button
			type="button"
			class="btn-danger"
			disabled={pending}
			aria-busy={pending}
			onclick={confirm}
		>
			{m.decks_delete_confirm({}, { locale })}
		</button>
		<button type="button" class="btn-secondary" disabled={pending} onclick={close}>
			{m.decks_delete_cancel({}, { locale })}
		</button>
	</div>
</Modal>

<style>
	.deck-delete-title {
		margin: 0 0 var(--space-2);
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 1.2rem;
		letter-spacing: 0.06em;
		text-transform: uppercase;
		color: var(--text-h);
	}

	.deck-delete-body,
	.deck-delete-name {
		margin: 0 0 var(--space-3);
		font-family: var(--tiny);
		font-size: var(--text-small);
		color: var(--text);
	}

	.deck-delete-name {
		color: var(--text-h);
		overflow-wrap: anywhere;
	}

	.deck-delete-error {
		margin: 0 0 var(--space-3);
		font-family: var(--tiny);
		font-size: var(--text-small);
		color: var(--danger);
	}

	.deck-delete-actions {
		display: flex;
		flex-wrap: wrap;
		gap: var(--space-2);
	}
</style>
