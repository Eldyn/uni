<!-- The Decks screen: browse, one deck, the shared-by-code view and the edit
     entry point. It owns the list and slot loads; the detail owns its own deck
     request. -->
<script lang="ts">
	import { onMount } from "svelte";
	import { storeI18n } from "$stores/i18n.svelte";
	import { storeAuth } from "$stores/auth.svelte";
	import { storeShop } from "$stores/shop.svelte";
	import { storeShopSpace } from "$stores/shopSpace.svelte";
	import * as m from "$lib/paraglide/messages.js";
	import { HOME_BACKGROUND_HINT_CSS } from "$lib/shaders/homePalette";
	import ShopBackdrop from "$components/shop/ShopBackdrop.svelte";
	import DeckDetail from "$components/decks/DeckDetail.svelte";
	import DeckPanel from "$components/decks/DeckPanel.svelte";
	import DeckUnlockDialog from "$components/decks/DeckUnlockDialog.svelte";
	import DecksBrowse from "$components/decks/DecksBrowse.svelte";
	import { sharedCodeFromSearch } from "$lib/decks/decksFormat";
	import { storeDecks } from "$stores/decksStore.svelte";

	type DecksView =
		| { kind: "browse" }
		| { kind: "detail"; deckId: number }
		| { kind: "shared"; code: string }
		| { kind: "edit"; deckId: number };

	const locale = $derived(storeI18n.locale);
	const isGuest = $derived(storeAuth.isGuest);
	const balance = $derived(storeShop.status === "ready" ? storeShop.balance : null);

	let view = $state<DecksView>({ kind: "browse" });
	let unlockOpen = $state(false);

	function refresh(): void {
		void storeDecks.listDecks();
		if (storeAuth.isLoggedIn) void storeDecks.loadSlots();
	}

	function openBrowse(): void {
		view = { kind: "browse" };
		refresh();
	}

	function openDetail(deckId: number): void {
		view = { kind: "detail", deckId };
	}

	function openShared(code: string): void {
		view = { kind: "shared", code };
	}

	function openEdit(deckId: number): void {
		view = { kind: "edit", deckId };
	}

	function copied(deckId: number): void {
		refresh();
		openDetail(deckId);
	}

	function deleted(): void {
		openBrowse();
	}

	function unlocked(): void {
		refresh();
		void storeShop.fetchMine();
	}

	onMount(() => {
		storeShopSpace.remember("decks");

		// INFO: a copied share link lands on /decks?code=CODE.
		const code = sharedCodeFromSearch(window.location.search);
		if (code !== null) openShared(code);

		refresh();
	});
</script>

<div class="decks-screen" style:background-color={HOME_BACKGROUND_HINT_CSS}>
	<ShopBackdrop dim={0.35} />

	<main class="decks-main">
		{#if view.kind === "browse"}
			<DecksBrowse
				decks={storeDecks.decks}
				status={storeDecks.status}
				failure={storeDecks.failure}
				slots={storeDecks.slots}
				slotsStatus={storeDecks.slotsStatus}
				{isGuest}
				onretry={refresh}
				onunlock={() => (unlockOpen = true)}
				onopen={openDetail}
				onopencode={openShared}
			/>
		{:else if view.kind === "detail"}
			<DeckDetail
				deckId={view.deckId}
				onback={openBrowse}
				onedit={openEdit}
				ondeleted={deleted}
				oncopied={copied}
			/>
		{:else if view.kind === "shared"}
			<DeckDetail
				shareCode={view.code}
				onback={openBrowse}
				onedit={openEdit}
				ondeleted={deleted}
				oncopied={copied}
			/>
		{:else}
			<div class="decks-editor">
				<button type="button" class="btn-secondary" onclick={() => openDetail(view.deckId)}>
					{m.decks_editor_back({}, { locale })}
				</button>
				<DeckPanel
					title={m.decks_editor_title({}, { locale })}
					body={m.decks_editor_body({}, { locale })}
				/>
			</div>
		{/if}
	</main>

	{#if storeDecks.slots}
		<DeckUnlockDialog
			bind:open={unlockOpen}
			slots={storeDecks.slots}
			{balance}
			onunlocked={unlocked}
		/>
	{/if}
</div>

<style>
	.decks-screen {
		position: relative;
		display: flex;
		flex-direction: column;
		height: 100%;
		min-height: 0;
		overflow-y: auto;
		padding: 1rem;
	}

	.decks-main {
		position: relative;
		z-index: 1;
		display: flex;
		flex-direction: column;
		gap: 1rem;
		min-width: 0;
		min-height: 0;
	}

	.decks-editor {
		display: flex;
		flex-direction: column;
		align-items: flex-start;
		gap: 1rem;
	}
</style>
