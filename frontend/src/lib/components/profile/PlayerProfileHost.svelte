<script lang="ts">
	/**
	 * @file PlayerProfileHost.svelte
	 * @brief Mounts the player profile modal once for the whole app and wires
	 * the card to the friends store and the open-profile store.
	 */
	import Modal from "$components/common/Modal.svelte";
	import PlayerProfileCard from "$components/profile/PlayerProfileCard.svelte";
	import { friendRelation } from "$components/profile/profileModel";
	import { chatStore } from "$stores/chat.svelte";
	import { storeAuth } from "$stores/auth.svelte";
	import { storeNavigation } from "$stores/navigation.svelte";
	import { storePlayerProfile } from "$stores/playerProfile.svelte";
	import { storeI18n } from "$stores/i18n.svelte";
	import * as m from "$lib/paraglide/messages.js";

	const username = $derived(storePlayerProfile.username);
	const relation = $derived(
		username
			? friendRelation(username, storeAuth.username, {
					friends: chatStore.friends.map((friend) => friend.username),
					incoming: chatStore.incomingRequests,
					outgoing: chatStore.outgoingRequests
				})
			: "none"
	);
	const online = $derived(
		chatStore.friends.find((friend) => friend.username === username)?.status === "online"
			? true
			: relation === "friend"
				? false
				: null
	);
	const canBeFriend = $derived(storeAuth.isLoggedIn && storeAuth.emailVerified);

	function close() {
		storePlayerProfile.close();
	}

	function openOwn() {
		close();
		storeNavigation.goto("profile");
	}
</script>

<Modal
	open={username !== null}
	onclose={close}
	titleId="player-profile-title"
	ariaLabel={m.player_profile_title({}, { locale: storeI18n.locale })}
	contentClass="pixel-corners"
>
	<PlayerProfileCard
		{username}
		{relation}
		status="ready"
		{online}
		{canBeFriend}
		onAdd={(name) => void chatStore.requestFriend(name)}
		onAccept={(name) => void chatStore.respondToRequest(name, true)}
		onRemove={(name) => void chatStore.removeFriend(name)}
		onOpenOwn={openOwn}
	/>
	<button
		type="button"
		class="pixel-bordered mx-auto mb-3 block px-3 py-1 font-pixel text-xs uppercase text-text-h"
		onclick={close}
	>
		{m.player_profile_close({}, { locale: storeI18n.locale })}
	</button>
</Modal>
