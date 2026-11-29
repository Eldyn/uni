<!-- Save the lobby's current configuration into the caller's own deck slots.
     Any member may save; the server answers rule_not_owned with the mods the
     caller does not own. Nothing is written locally. -->
<script lang="ts">
	import Modal from "$components/common/Modal.svelte";
	import { storeI18n } from "$stores/i18n.svelte";
	import * as m from "$lib/paraglide/messages.js";
	import { DECK_DESCRIPTION_LIMIT, DECK_NAME_LIMIT } from "$lib/decks/deckEditor";
	import { storeLobby, type SettingsUpdateResult } from "$stores/lobby.svelte";

	let {
		open = $bindable(false),
		ondone
	}: {
		open?: boolean;
		ondone: (name: string) => void;
	} = $props();

	const locale = $derived(storeI18n.locale);

	let name = $state("");
	let description = $state("");
	let pending = $state(false);
	let attempted = $state(false);
	let failure = $state<SettingsUpdateResult | null>(null);

	const nameLength = $derived([...name.trim()].length);
	const descriptionLength = $derived([...description].length);
	const nameError = $derived(
		nameLength === 0 ? "required" : nameLength > DECK_NAME_LIMIT ? "long" : null
	);
	const descriptionError = $derived(descriptionLength > DECK_DESCRIPTION_LIMIT);

	function reset(): void {
		name = "";
		description = "";
		pending = false;
		attempted = false;
		failure = null;
	}

	let wasOpen = false;
	$effect(() => {
		if (open && !wasOpen) reset();
		wasOpen = open;
	});

	async function save(event: SubmitEvent): Promise<void> {
		event.preventDefault();
		if (pending) return;
		attempted = true;
		failure = null;
		if (nameError !== null || descriptionError) return;

		pending = true;
		const result = await storeLobby.saveDeck(name.trim(), description.trim());
		pending = false;
		if (result.ok) {
			ondone(name.trim());
			open = false;
			return;
		}
		failure = result;
	}

	function failureTitle(value: SettingsUpdateResult): string {
		if (value.code === "rule_not_owned") return m.decks_lobby_save_missing({}, { locale });
		if (value.code === "sign_in_required") return m.decks_lobby_save_guest({}, { locale });
		if (value.code === "match_already_started") return m.decks_lobby_error_locked({}, { locale });
		if (value.code === "invalid_payload") return m.decks_lobby_error_invalid({}, { locale });
		if (value.code === "lobby_not_found") return m.decks_lobby_error_not_found({}, { locale });
		return m.decks_lobby_save_failed({}, { locale });
	}

	function missingIds(): string[] {
		if (failure?.code !== "rule_not_owned" || !failure.detail) return [];
		return failure.detail
			.split(",")
			.map((id) => id.trim())
			.filter((id) => id !== "");
	}
</script>

<Modal
	bind:open
	ariaLabel={m.decks_lobby_save_title({}, { locale })}
	contentClass="lobby-save-deck-modal"
	dismissible={!pending}
>
	<h2 class="lobby-save-title">{m.decks_lobby_save_title({}, { locale })}</h2>
	<p class="lobby-save-explain">{m.decks_lobby_save_explain({}, { locale })}</p>

	<form class="lobby-save-form" onsubmit={save} novalidate>
		<label class="lobby-save-field">
			<span class="lobby-save-label font-tiny">{m.decks_editor_name({}, { locale })}</span>
			<input
				class="lobby-save-control"
				type="text"
				maxlength={DECK_NAME_LIMIT}
				disabled={pending}
				bind:value={name}
				placeholder={m.decks_editor_name_placeholder({}, { locale })}
				aria-invalid={attempted && nameError !== null}
			/>
		</label>
		{#if attempted && nameError === "required"}
			<p class="lobby-save-error font-tiny" role="alert">
				{m.decks_editor_name_required({}, { locale })}
			</p>
		{:else if attempted && nameError === "long"}
			<p class="lobby-save-error font-tiny" role="alert">
				{m.decks_editor_name_too_long({ limit: DECK_NAME_LIMIT }, { locale })}
			</p>
		{/if}

		<label class="lobby-save-field">
			<span class="lobby-save-label font-tiny">{m.decks_editor_description({}, { locale })}</span>
			<textarea
				class="lobby-save-control lobby-save-description"
				rows="3"
				maxlength={DECK_DESCRIPTION_LIMIT}
				disabled={pending}
				bind:value={description}
				placeholder={m.decks_editor_description_placeholder({}, { locale })}
				aria-invalid={attempted && descriptionError}></textarea>
		</label>
		<p class="lobby-save-hint font-tiny">
			{m.decks_editor_description_counter(
				{ count: descriptionLength, limit: DECK_DESCRIPTION_LIMIT },
				{ locale }
			)}
		</p>
		{#if attempted && descriptionError}
			<p class="lobby-save-error font-tiny" role="alert">
				{m.decks_editor_description_too_long({ limit: DECK_DESCRIPTION_LIMIT }, { locale })}
			</p>
		{/if}

		{#if failure}
			<div class="lobby-save-failure pixel-bordered" role="alert">
				<p class="lobby-save-failure-title">{failureTitle(failure)}</p>
				{#if failure.code === "rule_not_owned"}
					{#if missingIds().length > 0}
						<ul class="lobby-save-missing">
							{#each missingIds() as modId (modId)}
								<li>
									<span class="lobby-save-missing-id">{modId}</span>
									<span class="lobby-save-missing-needs"
										>{m.decks_missing_mods_needs({}, { locale })}</span
									>
								</li>
							{/each}
						</ul>
					{:else if failure.detail}
						<p class="lobby-save-failure-detail font-tiny">{failure.detail}</p>
					{/if}
				{:else if failure.detail}
					<p class="lobby-save-failure-detail font-tiny">{failure.detail}</p>
				{/if}
			</div>
		{/if}

		<div class="lobby-save-actions">
			<button type="submit" class="btn" disabled={pending} aria-busy={pending}>
				{pending ? m.decks_editor_saving({}, { locale }) : m.decks_editor_save({}, { locale })}
			</button>
			<button type="button" class="btn-secondary" disabled={pending} onclick={() => (open = false)}>
				{m.decks_editor_cancel({}, { locale })}
			</button>
		</div>
	</form>
</Modal>

<style>
	.lobby-save-title {
		margin: 0;
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 1.2rem;
		letter-spacing: 0.04em;
		text-transform: uppercase;
		color: var(--text-h);
	}

	.lobby-save-explain {
		margin: 8px 0 12px;
		font-size: 13px;
		color: var(--text);
	}

	.lobby-save-form {
		display: flex;
		flex-direction: column;
		gap: 8px;
	}

	.lobby-save-field {
		display: flex;
		flex-direction: column;
		gap: 3px;
	}

	.lobby-save-label {
		color: var(--backdrop-text);
		letter-spacing: 0.06em;
		text-transform: uppercase;
	}

	.lobby-save-control {
		width: 100%;
		min-height: 44px;
		padding: 0.35rem 0.45rem;
		border: 1px solid var(--surface);
		border-radius: 0;
		background: var(--surface);
		color: var(--text-h);
	}

	.lobby-save-description {
		resize: vertical;
	}

	.lobby-save-hint {
		margin: 0;
		color: var(--text);
	}

	.lobby-save-error {
		margin: 0;
		color: var(--danger);
	}

	.lobby-save-failure {
		display: flex;
		flex-direction: column;
		gap: 6px;
		padding: 8px 12px;
		--pc-fill: var(--surface-deep);
		--pc-border: var(--danger);
	}

	.lobby-save-failure-title {
		margin: 0;
		font-family: var(--pypx);
		font-weight: 800;
		color: var(--danger);
	}

	.lobby-save-failure-detail {
		margin: 0;
		color: var(--text);
		overflow-wrap: anywhere;
	}

	.lobby-save-missing {
		display: flex;
		flex-wrap: wrap;
		gap: 6px;
		margin: 0;
		padding: 0;
		list-style: none;
	}

	.lobby-save-missing li {
		display: inline-flex;
		flex-direction: column;
		gap: 0.1rem;
		padding: 1px 6px;
		border: 1px solid var(--danger);
		color: var(--danger);
		overflow-wrap: anywhere;
	}

	.lobby-save-missing-id {
		font-weight: 700;
	}

	.lobby-save-missing-needs {
		font-size: 0.68rem;
		color: var(--text);
	}

	.lobby-save-actions {
		display: flex;
		flex-wrap: wrap;
		gap: 8px;
		margin-top: 4px;
	}
</style>
