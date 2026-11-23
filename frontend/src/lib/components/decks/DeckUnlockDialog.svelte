<!-- Buy the next deck slot. The slot number and price come from the server's
     slot answer; the client keeps no local price. An unlock route that is not
     there yet says so instead of leaving a broken button. -->
<script lang="ts">
	import Modal from "$components/common/Modal.svelte";
	import { storeI18n } from "$stores/i18n.svelte";
	import * as m from "$lib/paraglide/messages.js";
	import {
		newDeckRequestId,
		storeDecks,
		type DeckFailure,
		type DeckSlots
	} from "$stores/decksStore.svelte";

	let {
		open = $bindable(false),
		slots,
		balance,
		onunlocked
	}: {
		open?: boolean;
		slots: DeckSlots;
		/** The known economy balance, or null before it loads. */
		balance: number | null;
		onunlocked: () => void;
	} = $props();

	const locale = $derived(storeI18n.locale);
	const slot = $derived(slots.slots + 1);
	const price = $derived(slots.next_price ?? 0);
	const balanceAfter = $derived(balance === null ? null : balance - price);

	let pending = $state(false);
	let failure = $state<DeckFailure | null>(null);
	let notAvailable = $state(false);

	$effect(() => {
		if (!open) return;
		failure = null;
		notAvailable = false;
	});

	function close(): void {
		if (pending) return;
		open = false;
	}

	async function confirm(): Promise<void> {
		if (pending) return;
		pending = true;
		failure = null;
		const result = await storeDecks.unlockSlot(newDeckRequestId());
		pending = false;
		if (result.ok) {
			open = false;
			onunlocked();
			return;
		}
		failure = result;
		if (result.code === "not_found" || result.code === "unavailable") {
			notAvailable = true;
		}
	}

	function failureText(): string {
		if (failure === null) return "";
		if (failure.code === "insufficient_cash") {
			return m.decks_unlock_insufficient({ price, balance: balance ?? 0 }, { locale });
		}
		if (failure.code === "rate_limited") {
			return m.decks_unlock_rate_limited({ seconds: failure.retry_after_s ?? 0 }, { locale });
		}
		if (failure.code === "slots_full") return m.decks_unlock_slots_full({}, { locale });
		return m.decks_unlock_failed({}, { locale });
	}
</script>

<Modal
	bind:open
	ariaLabel={m.decks_unlock_title({ slot }, { locale })}
	contentClass="deck-unlock-modal"
	dismissible={!pending}
>
	<h2 class="deck-unlock-title">{m.decks_unlock_title({ slot }, { locale })}</h2>
	<p class="deck-unlock-body">{m.decks_unlock_body({ slot, price }, { locale })}</p>

	{#if balance !== null}
		<dl class="deck-unlock-facts">
			<div>
				<dt>{m.decks_unlock_balance_label({}, { locale })}</dt>
				<dd>{balance}</dd>
			</div>
			{#if balanceAfter !== null}
				<div>
					<dt>{m.decks_unlock_balance_after_label({}, { locale })}</dt>
					<dd>{balanceAfter}</dd>
				</div>
			{/if}
		</dl>
	{/if}

	{#if notAvailable}
		<p class="deck-unlock-not-available" role="status">
			{m.decks_unlock_not_available({}, { locale })}
		</p>
	{:else if failure}
		<p class="deck-unlock-error" role="alert">{failureText()}</p>
	{/if}

	<div class="deck-unlock-actions">
		{#if !notAvailable}
			<button type="button" class="btn" disabled={pending} aria-busy={pending} onclick={confirm}>
				{pending
					? m.decks_unlock_pending({}, { locale })
					: m.decks_unlock_confirm({ price }, { locale })}
			</button>
		{/if}
		<button type="button" class="btn-secondary" disabled={pending} onclick={close}>
			{m.decks_unlock_cancel({}, { locale })}
		</button>
	</div>
</Modal>

<style>
	.deck-unlock-title {
		margin: 0 0 var(--space-2);
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 1.2rem;
		letter-spacing: 0.06em;
		text-transform: uppercase;
		color: var(--text-h);
	}

	.deck-unlock-body {
		margin: 0 0 var(--space-3);
		font-family: var(--tiny);
		font-size: var(--text-small);
		color: var(--text);
	}

	.deck-unlock-facts {
		display: flex;
		flex-wrap: wrap;
		gap: var(--space-2) var(--space-4);
		margin: 0 0 var(--space-3);
	}

	.deck-unlock-facts div {
		display: flex;
		flex-direction: column;
		gap: 0.15rem;
	}

	.deck-unlock-facts dt {
		font-family: var(--tiny);
		font-size: 0.72rem;
		letter-spacing: 0.06em;
		text-transform: uppercase;
		color: var(--backdrop-text);
	}

	.deck-unlock-facts dd {
		margin: 0;
		font-family: var(--pypx);
		font-weight: 800;
		color: var(--text-h);
	}

	.deck-unlock-not-available,
	.deck-unlock-error {
		margin: 0 0 var(--space-3);
		font-family: var(--tiny);
		font-size: var(--text-small);
	}

	.deck-unlock-not-available {
		color: var(--gold);
	}

	.deck-unlock-error {
		color: var(--danger);
	}

	.deck-unlock-actions {
		display: flex;
		flex-wrap: wrap;
		gap: var(--space-2);
	}
</style>
