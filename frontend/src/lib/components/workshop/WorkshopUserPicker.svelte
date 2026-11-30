<!-- The Workshop whitelist picker: the author's friends as one-click chips,
     plus a player search. The UI shows display names; only usernames go into
     the state and the request. The client holds no numeric id at all. -->
<script lang="ts">
	import { chatStore } from "$stores/chat.svelte";
	import { storeI18n } from "$stores/i18n.svelte";
	import * as m from "$lib/paraglide/messages.js";
	import { storeWorkshop, type WorkshopUserRef } from "$stores/workshopStore.svelte";
	import { addUsername, removeUsername } from "$lib/workshop/wizardModel";

	let {
		value,
		pending = false,
		onchange
	}: {
		/** The chosen usernames, in the author's order. */
		value: string[];
		/** True while a save is in flight; the picker stops taking input. */
		pending?: boolean;
		onchange: (names: string[]) => void;
	} = $props();

	const locale = $derived(storeI18n.locale);

	type SearchState = "idle" | "searching" | "done" | "not_found" | "error";
	let query = $state("");
	let searchState = $state<SearchState>("idle");
	let results = $state<WorkshopUserRef[]>([]);
	/** Display names learned from a search, keyed by username. */
	let labels = $state<Record<string, string>>({});

	const friends = $derived(
		chatStore.friends.map((friend) => friend.username).filter((name) => !value.includes(name))
	);
	const offered = $derived(results.filter((result) => !value.includes(result.username)));

	function labelOf(username: string): string {
		return labels[username] ?? username;
	}

	function add(username: string, displayName: string): void {
		if (pending) return;
		labels = { ...labels, [username]: displayName || username };
		results = [];
		searchState = "idle";
		onchange(addUsername(value, username));
	}

	function remove(username: string): void {
		if (pending) return;
		onchange(removeUsername(value, username));
	}

	async function search(event: SubmitEvent): Promise<void> {
		event.preventDefault();
		const typed = query.trim();
		if (typed === "" || pending || searchState === "searching") return;

		searchState = "searching";
		results = [];
		const result = await storeWorkshop.lookupWorkshopUsers(typed);
		if (!result.ok) {
			searchState = result.code === "not_found" ? "not_found" : "error";
			return;
		}
		results = result.data;
		searchState = result.data.length === 0 ? "not_found" : "done";
	}
</script>

<div class="workshop-user-picker">
	{#if value.length === 0}
		<p class="workshop-user-empty font-tiny">{m.workshop_wizard_whitelist_none({}, { locale })}</p>
	{:else}
		<ul class="workshop-user-chips" aria-label={m.workshop_wizard_whitelist_title({}, { locale })}>
			{#each value as username (username)}
				<li class="workshop-user-chip pixel-bordered">
					<span class="workshop-user-name font-tiny">{labelOf(username)}</span>
					<button
						type="button"
						class="workshop-user-remove"
						disabled={pending}
						title={m.workshop_edit_whitelist_remove({}, { locale })}
						aria-label="{m.workshop_edit_whitelist_remove({}, { locale })}: {labelOf(username)}"
						onclick={() => remove(username)}
					>
						<i class="pia pixelart-icons-font-close" aria-hidden="true"></i>
					</button>
				</li>
			{/each}
		</ul>
	{/if}

	<form class="workshop-user-search" onsubmit={search}>
		<label class="workshop-user-field">
			<span class="workshop-user-label font-tiny"
				>{m.workshop_wizard_whitelist_search({}, { locale })}</span
			>
			<input
				class="workshop-user-input font-tiny"
				type="text"
				autocomplete="off"
				spellcheck="false"
				disabled={pending || searchState === "searching"}
				bind:value={query}
			/>
		</label>
		<button
			type="submit"
			class="btn-secondary"
			disabled={pending || searchState === "searching" || query.trim() === ""}
		>
			{searchState === "searching"
				? m.workshop_wizard_whitelist_searching({}, { locale })
				: m.workshop_wizard_whitelist_search_action({}, { locale })}
		</button>
	</form>

	<p class="workshop-user-hint font-tiny">
		{m.workshop_wizard_whitelist_search_hint({}, { locale })}
	</p>

	{#if searchState === "not_found"}
		<p class="workshop-user-status font-tiny" role="status">
			{m.workshop_wizard_whitelist_not_found({}, { locale })}
		</p>
	{:else if searchState === "error"}
		<p class="workshop-user-error font-tiny" role="alert">
			{m.workshop_wizard_whitelist_unavailable({}, { locale })}
		</p>
	{:else if offered.length > 0}
		<ul
			class="workshop-user-results"
			aria-label={m.workshop_wizard_whitelist_results({}, { locale })}
		>
			{#each offered as result (result.username)}
				<li class="workshop-user-result pixel-bordered">
					<span class="workshop-user-name font-tiny">{result.display_name}</span>
					<button
						type="button"
						class="workshop-user-add"
						disabled={pending}
						aria-label="{m.workshop_wizard_whitelist_add({}, { locale })}: {result.display_name}"
						onclick={() => add(result.username, result.display_name)}
					>
						{m.workshop_wizard_whitelist_add({}, { locale })}
					</button>
				</li>
			{/each}
		</ul>
	{/if}

	<div class="workshop-user-friends">
		<h5 class="workshop-user-friends-title font-tiny">
			{m.workshop_wizard_whitelist_friends({}, { locale })}
		</h5>
		{#if friends.length === 0}
			<p class="workshop-user-empty font-tiny">
				{m.workshop_wizard_whitelist_no_friends({}, { locale })}
			</p>
		{:else}
			<ul class="workshop-user-chips">
				{#each friends as username (username)}
					<li>
						<button
							type="button"
							class="workshop-user-friend pixel-bordered"
							disabled={pending}
							aria-label="{m.workshop_wizard_whitelist_add({}, { locale })}: {username}"
							onclick={() => add(username, username)}
						>
							<i class="pia pixelart-icons-font-plus" aria-hidden="true"></i>
							<span class="font-tiny">{username}</span>
						</button>
					</li>
				{/each}
			</ul>
		{/if}
	</div>
</div>

<style>
	.workshop-user-picker {
		display: flex;
		flex-direction: column;
		gap: var(--space-2);
		min-width: 0;
	}

	.workshop-user-chips {
		display: flex;
		flex-wrap: wrap;
		gap: var(--space-2);
		margin: 0;
		padding: 0;
		list-style: none;
	}

	.workshop-user-chip {
		display: flex;
		align-items: center;
		gap: var(--space-1);
		max-width: 100%;
		padding: 0 var(--space-1) 0 var(--space-2);
		--pc-fill: var(--surface);
		--pc-border: var(--border);
	}

	.workshop-user-name {
		min-width: 0;
		overflow-wrap: anywhere;
		color: var(--text-h);
	}

	.workshop-user-remove {
		display: flex;
		align-items: center;
		justify-content: center;
		width: 36px;
		height: 36px;
		background: transparent;
		border: none;
		color: var(--danger);
		cursor: pointer;
	}

	.workshop-user-search {
		display: flex;
		flex-wrap: wrap;
		align-items: flex-end;
		gap: var(--space-2);
	}

	.workshop-user-field {
		display: flex;
		flex: 1 1 12rem;
		flex-direction: column;
		gap: 0.25rem;
		min-width: 0;
	}

	.workshop-user-label {
		color: var(--text);
	}

	.workshop-user-input {
		width: 100%;
		min-width: 0;
		min-height: 44px;
		padding: 0.35rem 0.45rem;
		border: 1px solid var(--surface);
		border-radius: 0;
		background: var(--surface);
		color: var(--text-h);
	}

	.workshop-user-results {
		display: flex;
		flex-direction: column;
		gap: var(--space-1);
		margin: 0;
		padding: 0;
		list-style: none;
	}

	.workshop-user-result {
		display: flex;
		align-items: center;
		justify-content: space-between;
		gap: var(--space-2);
		min-width: 0;
		padding: 0 var(--space-2);
		--pc-fill: var(--surface-deep);
		--pc-border: var(--border);
	}

	.workshop-user-add {
		min-height: 40px;
		padding: 0 var(--space-2);
		background: transparent;
		border: none;
		color: var(--accent);
		font-family: var(--tiny);
		font-size: var(--text-small);
		cursor: pointer;
	}

	.workshop-user-hint,
	.workshop-user-empty,
	.workshop-user-status {
		margin: 0;
		color: var(--text);
	}

	.workshop-user-error {
		margin: 0;
		color: var(--danger);
	}

	.workshop-user-friends-title {
		margin: 0 0 var(--space-1);
		font-family: var(--pypx);
		font-weight: 800;
		letter-spacing: 0.06em;
		text-transform: uppercase;
		color: var(--text-h);
	}

	.workshop-user-friend {
		display: inline-flex;
		align-items: center;
		gap: var(--space-1);
		min-height: 40px;
		padding: 0 var(--space-2);
		color: var(--text-h);
		cursor: pointer;
		--pc-fill: var(--surface-deep);
		--pc-border: var(--border);
	}

	.workshop-user-friend:hover,
	.workshop-user-friend:focus-visible {
		--pc-border: var(--accent);
	}

	@media (max-width: 390px) {
		.workshop-user-search {
			flex-direction: column;
			align-items: stretch;
		}
	}
</style>
