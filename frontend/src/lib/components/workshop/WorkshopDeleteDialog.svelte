<!-- Delete confirmation shared by the detail and edit screens. It states the
     consequence the server cannot undo: open lobbies keep their staged copy
     until they end. -->
<script lang="ts">
	import Modal from "$components/common/Modal.svelte";
	import { storeI18n } from "$stores/i18n.svelte";
	import * as m from "$lib/paraglide/messages.js";
	import { storeWorkshop, type WorkshopFailure } from "$stores/workshopStore.svelte";

	let {
		open = $bindable(false),
		modId,
		ondone
	}: {
		open?: boolean;
		modId: string;
		ondone: () => void;
	} = $props();

	const locale = $derived(storeI18n.locale);
	let pending = $state(false);
	let failure = $state<WorkshopFailure | null>(null);

	function close(): void {
		if (pending) return;
		open = false;
		failure = null;
	}

	async function confirm(): Promise<void> {
		if (pending) return;
		pending = true;
		failure = null;
		const result = await storeWorkshop.deleteWorkshopMod(modId);
		pending = false;
		if (result.ok) {
			open = false;
			ondone();
			return;
		}
		failure = result;
	}
</script>

<Modal
	bind:open
	onclose={close}
	ariaLabel={m.workshop_delete_confirm_title({}, { locale })}
	contentClass="workshop-delete-modal"
	dismissible={!pending}
>
	<h2 class="workshop-delete-title">{m.workshop_delete_confirm_title({}, { locale })}</h2>
	<p class="workshop-delete-body">{m.workshop_delete_confirm_body({}, { locale })}</p>
	<p class="workshop-delete-mod font-tiny">{modId}</p>

	{#if failure}
		<p class="workshop-delete-error" role="alert">
			{failure.code === "unavailable"
				? m.workshop_error_unavailable({}, { locale })
				: m.workshop_delete_failed({}, { locale })}
			{#if failure.detail}<span> {failure.detail}</span>{/if}
		</p>
	{/if}

	<div class="workshop-delete-actions">
		<button
			type="button"
			class="btn-danger"
			disabled={pending}
			aria-busy={pending}
			onclick={confirm}
		>
			{m.workshop_delete_confirm({}, { locale })}
		</button>
		<button type="button" class="btn-secondary" disabled={pending} onclick={close}>
			{m.workshop_delete_cancel({}, { locale })}
		</button>
	</div>
</Modal>

<style>
	.workshop-delete-title {
		margin: 0 0 var(--space-2);
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 1.2rem;
		letter-spacing: 0.06em;
		text-transform: uppercase;
		color: var(--text-h);
	}

	.workshop-delete-body,
	.workshop-delete-mod {
		margin: 0 0 var(--space-3);
		font-family: var(--tiny);
		font-size: var(--text-small);
		color: var(--text);
	}

	.workshop-delete-mod {
		color: var(--text-h);
		overflow-wrap: anywhere;
	}

	.workshop-delete-error {
		margin: 0 0 var(--space-3);
		font-family: var(--tiny);
		font-size: var(--text-small);
		color: var(--danger);
	}

	.workshop-delete-actions {
		display: flex;
		flex-wrap: wrap;
		gap: var(--space-2);
	}
</style>
