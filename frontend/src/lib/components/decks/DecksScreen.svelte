<!-- The Decks screen: browse, one deck, the shared-by-code view and the create
     and edit editor. It owns the list and slot loads; the detail and editor
     own their own deck requests. -->
<script lang="ts">
	import { onMount } from "svelte";
	import { storeAuth } from "$stores/auth.svelte";
	import { storeShop } from "$stores/shop.svelte";
	import { storeShopSpace } from "$stores/shopSpace.svelte";
	import { HOME_BACKGROUND_HINT_CSS } from "$lib/shaders/homePalette";
	import ShopBackdrop from "$components/shop/ShopBackdrop.svelte";
	import DeckDetail from "$components/decks/DeckDetail.svelte";
	import DeckEditor from "$components/decks/DeckEditor.svelte";
	import DeckUnlockDialog from "$components/decks/DeckUnlockDialog.svelte";
	import DecksBrowse from "$components/decks/DecksBrowse.svelte";
	import { sharedCodeFromSearch } from "$lib/decks/decksFormat";
	import { storeDecks, type DeckListQuery } from "$stores/decksStore.svelte";

	const BROWSE_PAGE_SIZE = 50;

	type DecksView =
		| { kind: "browse" }
		| { kind: "detail"; deckId: number }
		| { kind: "shared"; code: string }
		| { kind: "edit"; deckId: number | null };

	const isGuest = $derived(storeAuth.isGuest);
	const balance = $derived(storeShop.status === "ready" ? storeShop.balance : null);

	let view = $state<DecksView>({ kind: "browse" });
	let unlockOpen = $state(false);
	// INFO: the filters and page outlive the browse view, so a return from a
	//       deck lands on the same page.
	let browseQuery = $state<DeckListQuery>({ scope: "own", limit: BROWSE_PAGE_SIZE, offset: 0 });

	async function loadPage(query: DeckListQuery): Promise<void> {
		browseQuery = query;
		const result = await storeDecks.listDecks(query);
		const offset = query.offset ?? 0;
		// INFO: deleting the last deck of a page leaves it empty; step back.
		if (result.ok && result.data.length === 0 && offset > 0 && storeDecks.total > 0) {
			const lastOffset = Math.floor((storeDecks.total - 1) / (query.limit ?? BROWSE_PAGE_SIZE));
			await loadPage({ ...query, offset: lastOffset * (query.limit ?? BROWSE_PAGE_SIZE) });
		}
	}

	function refresh(): void {
		void loadPage(browseQuery);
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

	function openCreate(): void {
		view = { kind: "edit", deckId: null };
	}

	function saved(deckId: number): void {
		refresh();
		openDetail(deckId);
	}

	function backFromEdit(): void {
		if (view.kind !== "edit") return;
		if (view.deckId === null) {
			openBrowse();
			return;
		}
		openDetail(view.deckId);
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
				total={storeDecks.total}
				offset={storeDecks.offset}
				pageSize={storeDecks.pageSize}
				query={browseQuery}
				onquery={(next) => void loadPage(next)}
				status={storeDecks.status}
				failure={storeDecks.failure}
				slots={storeDecks.slots}
				slotsStatus={storeDecks.slotsStatus}
				{isGuest}
				onretry={refresh}
				onunlock={() => (unlockOpen = true)}
				onopen={openDetail}
				onopencode={openShared}
				oncreate={openCreate}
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
			<DeckEditor deckId={view.deckId} onback={backFromEdit} onsaved={saved} />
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
</style>
