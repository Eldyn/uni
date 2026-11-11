<script lang="ts">
	import { storeContentUpdate, type ContentUpdateStore } from "$stores/contentUpdate.svelte";
	import { storeGame } from "$stores/game.svelte";
	import { storeI18n } from "$stores/i18n.svelte";
	import * as m from "$lib/paraglide/messages.js";

	let {
		store = storeContentUpdate,
		inMatch = () => storeGame.inMatch
	}: { store?: ContentUpdateStore; inMatch?: () => boolean } = $props();
</script>

<!-- INFO: a reload would drop the player from a live match, so the notice
     waits until the match ends. -->
{#if store.visible && !inMatch()}
	<div class="content-update-notice pixel-bordered" role="status" aria-live="polite">
		<i class="pia pixelart-icons-font-reload notice-icon" aria-hidden="true"></i>
		<p class="notice-text">
			{m.content_update_available({}, { locale: storeI18n.locale })}
		</p>
		<div class="notice-actions">
			<button type="button" class="btn-secondary notice-button" onclick={() => store.refresh()}>
				{m.content_update_refresh({}, { locale: storeI18n.locale })}
			</button>
			<button
				type="button"
				class="notice-button notice-dismiss"
				onclick={() => store.dismiss()}
				aria-label={m.content_update_dismiss({}, { locale: storeI18n.locale })}
				title={m.content_update_dismiss({}, { locale: storeI18n.locale })}
			>
				<i class="pia pixelart-icons-font-close" aria-hidden="true"></i>
			</button>
		</div>
	</div>
{/if}

<style>
	/* INFO: top edge on purpose. The shop buy bar (sticky bottom) and the chat
	   launcher (bottom-right in the shell) own the bottom; in a match the
	   launcher moves top-right, so the right inset keeps its 3rem + 1rem
	   footprint free. z-index sits under modals and toasts (10000). */
	.content-update-notice {
		--pc-border: var(--accent);
		--pc-fill: var(--surface);

		position: fixed;
		top: 0.5rem;
		left: 1rem;
		right: 5rem;
		z-index: 9500;
		max-width: 32rem;
		margin-inline: auto;
		margin-top: env(safe-area-inset-top, 0px);
		display: flex;
		align-items: center;
		gap: 0.75rem;
		padding: 0.25rem 0.25rem 0.25rem 0.75rem;
		color: var(--text-h);
		box-shadow: var(--elevation-2);
		animation: notice-drop 0.3s steps(4, end);
	}

	@keyframes notice-drop {
		from {
			transform: translateY(-120%);
		}
		to {
			transform: translateY(0);
		}
	}

	@media (prefers-reduced-motion: reduce) {
		.content-update-notice {
			animation: none;
		}
	}

	:global(body.director-clean-view) .content-update-notice {
		display: none;
	}

	.notice-icon {
		flex-shrink: 0;
		color: var(--accent);
	}

	.notice-text {
		flex: 1;
		min-width: 0;
		margin: 0;
		font-family: var(--tiny);
		font-size: var(--text-small);
		line-height: 1.4;
	}

	.notice-actions {
		display: flex;
		flex-shrink: 0;
		align-items: center;
		gap: 0.25rem;
	}

	.notice-button {
		min-width: 44px;
		min-height: 44px;
		padding: 0 0.75rem;
		font-size: var(--text-small);
	}

	.notice-dismiss {
		display: flex;
		align-items: center;
		justify-content: center;
		padding: 0;
		background: transparent;
		border: none;
		color: inherit;
		cursor: pointer;
		opacity: 0.7;
	}

	.notice-dismiss:hover,
	.notice-dismiss:focus-visible {
		opacity: 1;
	}

	.notice-dismiss:focus-visible {
		outline: 2px solid var(--accent);
		outline-offset: -4px;
	}
</style>
