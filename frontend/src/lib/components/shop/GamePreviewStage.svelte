<!-- The shop game preview: the real game board on a mock match that loops a
     scripted draw, play and win, showing the override item in place of the
     equipped one. The board mounts only once a quarter of the stage is on
     screen, unmounts (script paused) while it is off-screen or the tab is
     hidden, and holds the single preview lease, so only one game canvas is
     ever alive. Without WebGL, under reduced motion, in a real match, without
     a username or after losing the lease, the stage shows a still poster. -->
<script lang="ts">
	import { onDestroy, onMount, untrack } from "svelte";
	import GameBoard, { type GameBoardPreview } from "$components/game/GameBoard.svelte";
	import { shopItemText } from "$components/shop/ItemCard.svelte";
	import { fireCosmeticFx } from "$lib/cosmetics/fxHooks";
	import {
		overrideCosmeticView,
		provideCosmeticView,
		storeCosmeticView,
		type TableLook
	} from "$lib/cosmetics/cosmeticView.svelte";
	import { acquireLease, onLeaseReleased, type Lease } from "$lib/gamePreview/previewLease";
	import { buildPreviewMatch } from "$lib/gamePreview/previewMatch";
	import {
		buildPreviewSteps,
		createPreviewDriver,
		type PreviewDriver,
		type PreviewStepKind
	} from "$lib/gamePreview/previewScript";
	import { acquirePreview, type PreviewHandle } from "$lib/gamePreview/previewSession";
	import type { MatchEventBeat } from "$lib/stores/matchEventMap";
	import { assetUrl } from "$lib/utils/assetUrl";
	import { storeAuth } from "$stores/auth.svelte";
	import { storeGame } from "$stores/game.svelte";
	import { storeI18n } from "$stores/i18n.svelte";
	import { storeWebglCapability } from "$stores/webglCapability.svelte";

	let {
		override,
		posterUrl,
		label
	}: {
		/** The table slots to show in place of the equipped items. */
		override: Partial<TableLook>;
		/** The still art for the poster; null shows the neutral table. */
		posterUrl: string | null;
		/** The accessible name of the stage. */
		label: string;
	} = $props();

	const VISIBLE_RATIO = 0.25;
	const WIN_LABEL_MS = 1200;
	const NEUTRAL_POSTER = "/assets/playmat.png";

	interface Session {
		lease: Lease;
		handle: PreviewHandle;
		driver: PreviewDriver;
	}

	const view = overrideCosmeticView(storeCosmeticView, () => override);
	provideCosmeticView(view);

	const beatListeners = new Set<(beat: MatchEventBeat) => void>();
	const beatSource: GameBoardPreview = {
		subscribeBeats(listener) {
			beatListeners.add(listener);
			return () => {
				beatListeners.delete(listener);
			};
		}
	};

	let stageElement = $state<HTMLElement | null>(null);
	let onScreen = $state(false);
	let seenOnScreen = $state(false);
	let tabVisible = $state(typeof document === "undefined" || document.visibilityState !== "hidden");
	/** A newer stage took the lease; cleared when a holder gives it back. */
	let lostLease = $state(false);
	/** The store refused the preview (a real match is starting). */
	let refused = $state(false);
	let session = $state.raw<Session | null>(null);
	let winShown = $state(false);
	let winTimer: ReturnType<typeof setTimeout> | null = null;

	const eligible = $derived(
		storeWebglCapability.hardwareAccelerated &&
			!storeWebglCapability.reducedMotion &&
			!storeGame.inMatch &&
			storeAuth.username !== ""
	);
	const sessionWanted = $derived(eligible && seenOnScreen && !lostLease && !refused);
	const running = $derived(session !== null && onScreen && tabVisible);
	const stageState = $derived.by(() => {
		if (session !== null) return running ? "live" : "paused";
		if (eligible && !seenOnScreen && !lostLease && !refused) return "loading";
		return "poster";
	});

	const locale = $derived(storeI18n.locale);
	const winText = $derived(shopItemText("shop_preview_win", "WIN!", locale));
	const posterSrc = $derived(posterUrl ?? assetUrl(NEUTRAL_POSTER));

	function hideWinLabel(): void {
		if (winTimer !== null) clearTimeout(winTimer);
		winTimer = null;
		winShown = false;
	}

	function onStep(kind: PreviewStepKind): void {
		if (kind !== "win") return;
		fireCosmeticFx("win", view);
		hideWinLabel();
		winShown = true;
		winTimer = setTimeout(hideWinLabel, WIN_LABEL_MS);
	}

	function endSession(): void {
		const ending = session;
		if (ending === null) return;
		session = null;
		hideWinLabel();
		ending.driver.stop();
		ending.handle.release();
		ending.lease.release();
	}

	function startSession(): void {
		if (session !== null) return;
		const lease = acquireLease(() => {
			lostLease = true;
			endSession();
		});
		const base = buildPreviewMatch(storeAuth.username);
		const handle = acquirePreview(base);
		if (handle === null) {
			refused = true;
			lease.release();
			return;
		}
		const driver = createPreviewDriver({
			handle,
			base,
			steps: buildPreviewSteps(base, storeAuth.username),
			emitBeat: (beat) => {
				for (const listener of [...beatListeners]) listener(beat);
			},
			onStep,
			onInactive: endSession
		});
		session = { lease, handle, driver };
	}

	$effect(() => {
		if (!sessionWanted) untrack(endSession);
		else if (session === null) untrack(startSession);
	});

	// INFO: a real match frame or a logout reset ends the borrowed store while
	// the script is paused too, when the driver cannot notice it.
	$effect(() => {
		if (session !== null && !session.handle.active) untrack(endSession);
	});

	$effect(() => {
		const current = session;
		if (current === null) return;
		if (running) {
			current.driver.start();
			current.driver.resume();
		} else {
			current.driver.pause();
			untrack(hideWinLabel);
		}
	});

	$effect(() => {
		if (storeGame.inMatch) refused = false;
	});

	onMount(() => {
		const onVisibilityChange = () => {
			tabVisible = document.visibilityState !== "hidden";
		};
		document.addEventListener("visibilitychange", onVisibilityChange);
		const stopListening = onLeaseReleased(() => {
			lostLease = false;
		});

		let observer: IntersectionObserver | null = null;
		if (typeof IntersectionObserver === "undefined") {
			onScreen = true;
			seenOnScreen = true;
		} else if (stageElement !== null) {
			observer = new IntersectionObserver(
				(entries) => {
					const entry = entries[entries.length - 1];
					if (entry === undefined) return;
					onScreen = entry.isIntersecting && entry.intersectionRatio >= VISIBLE_RATIO;
					if (onScreen) seenOnScreen = true;
				},
				{ threshold: [0, VISIBLE_RATIO] }
			);
			observer.observe(stageElement);
		}

		return () => {
			document.removeEventListener("visibilitychange", onVisibilityChange);
			stopListening();
			observer?.disconnect();
		};
	});

	onDestroy(endSession);
</script>

<div
	class="game-preview-stage"
	data-state={stageState}
	role="img"
	aria-label={label}
	bind:this={stageElement}
>
	{#if stageState === "live"}
		<div class="preview-board" aria-hidden="true">
			<GameBoard preview={beatSource} />
		</div>
		{#if winShown}
			<span class="win-label pixel-bordered" aria-hidden="true">{winText}</span>
		{/if}
	{:else}
		<img class="preview-poster" src={posterSrc} alt="" draggable="false" />
	{/if}
</div>

<style>
	.game-preview-stage {
		position: relative;
		width: 100%;
		aspect-ratio: 4 / 3;
		overflow: hidden;
		border: 2px solid var(--border);
		background: var(--table);
		contain: layout paint;
	}

	.preview-board {
		position: absolute;
		inset: 0;
	}

	.preview-poster {
		display: block;
		width: 100%;
		height: 100%;
		object-fit: cover;
		image-rendering: pixelated;
		-webkit-user-select: none;
		user-select: none;
	}

	.win-label {
		--pc-fill: var(--surface-deep);
		--pc-border: var(--accent);
		position: absolute;
		top: 50%;
		left: 50%;
		z-index: 3;
		transform: translate(-50%, -50%);
		padding: 6px 14px;
		font-family: var(--font-pixel);
		font-size: 1.5rem;
		color: var(--accent);
		pointer-events: none;
		white-space: nowrap;
	}
</style>
