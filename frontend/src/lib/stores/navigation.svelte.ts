/**
 * @file navigation.svelte.ts
 * @brief Manager of the application's internal routing (Single Page Application).
 * Mirrors navigation onto `window.history` so the browser/OS back gesture
 * (including mobile swipe-back) drives the "Back" action.
 */

import { storeAnalytics } from "./analytics.svelte";
import { storeAuth } from "./auth.svelte";
import { storeGame } from "./game.svelte";
import { storeI18n } from "./i18n.svelte";
import { storeLobby } from "./lobby.svelte";
import { storeShopSpace } from "./shopSpace.svelte";
import { ws } from "./ws.svelte";
import type { AvatarSlot } from "$lib/avatar/types";

/**
 * @typedef AppScreen
 * @brief List of the screens available in the frontend application.
 */
export type AppScreen =
	| "main"
	| "lobbies"
	| "lobby"
	| "game"
	| "profile"
	| "stats"
	| "decks"
	| "shop"
	| "wardrobe"
	| "collection"
	| "workshop"
	| "settings";

const SCREEN_PATHS: Record<AppScreen, string> = {
	main: "/",
	lobbies: "/browse",
	lobby: "/lobby",
	game: "/play",
	profile: "/profile",
	stats: "/profile/stats",
	decks: "/decks",
	shop: "/shop",
	wardrobe: "/wardrobe",
	collection: "/collection",
	workshop: "/workshop",
	settings: "/settings"
};

const PATH_SCREENS: Record<string, AppScreen> = Object.fromEntries(
	Object.entries(SCREEN_PATHS).map(([screen, path]) => [path, screen as AppScreen])
);

/**
 * Old paths that now land on a different screen. The Wardrobe is the Avatar
 * section of My Collection, so `/wardrobe` opens the collection. The
 * collection itself used to live at `/customisation`. A screen name persisted
 * in localStorage goes through the same map, keyed by its old path.
 */
const PATH_REDIRECTS: Record<string, AppScreen> = {
	"/wardrobe": "collection",
	"/customisation": "collection"
};

/**
 * Resolves a screen id that now opens another screen, for in-app and history
 * moves. The old Wardrobe screen is the collection's Avatar section.
 */
function redirectScreen(screen: AppScreen): AppScreen {
	return screen === "wardrobe" ? "collection" : screen;
}

/** The state a redirected screen id sets once its move is accepted. */
function applyRedirect(requested: AppScreen): void {
	if (requested === "wardrobe") storeShopSpace.section = "avatar";
}

/** Maps a screen to the URL path it should be reachable at. */
export function pathForScreen(screen: AppScreen): string {
	return SCREEN_PATHS[screen];
}

/** Maps a URL path back to its screen, or null if it isn't one of ours. */
export function screenForPath(path: string): AppScreen | null {
	return PATH_REDIRECTS[path] ?? PATH_SCREENS[path] ?? null;
}

/** Matches the share-link format produced by LobbyScreen's invite copy button. */
const INVITE_PATH = /^\/invite\/([A-Za-z0-9]{6})$/;

/**
 * Matches magic-link verification URLs.
 * /profile/verify/<code> is already served index.html by http::IsClientRoute
 * (src/common/http_utils.cpp:24-32) — no backend route change needed; don't add a redundant one.
 */
const VERIFY_PATH = /^\/profile\/verify\/(\d{6})$/;

/**
 * Matches password-reset magic-link URLs. Like VERIFY_PATH this is a
 * client-only route served index.html by http::IsClientRoute — no backend
 * route is registered for it.
 */
const RESET_PATH = /^\/reset-password\/([A-Za-z0-9_-]{43})$/;
/**
 * @typedef HistoryState
 * @brief Shape of the object pushed to `window.history` on every navigation,
 * so the browser/OS back gesture can restore it via `popstate`.
 */
interface HistoryState {
	screen: AppScreen;
	authModalOpen: boolean;
	authTab: "login" | "register";
	settingsOpen: boolean;
	verifyModalOpen?: boolean;
	resetModalOpen?: boolean;
	/** In-app entries below this one; 0 is the entry the app loaded on. */
	depth?: number;
	/** The screen's own sub-view, e.g. a deck detail; absent on its base view. */
	view?: string;
	/** How many sub-view entries sit above the screen's own entry. */
	views?: number;
}

/**
 * @brief Per-screen validity checks, keyed by screen name.
 * A screen with no entry here is always valid (e.g. "main", "decks",
 * "shop" don't depend on any transient state). Screens absent from this
 * map are backed by state that a stale `window.history` entry can outlive
 * (the lobby/match/session may have ended since that entry was pushed), so
 * a back/forward gesture landing on one must be re-checked against the
 * live store before it's actually applied.
 */
const SCREEN_GUARDS: Partial<Record<AppScreen, () => boolean>> = {
	lobbies: () => storeAuth.isLoggedIn || storeAuth.isGuest,
	lobby: () => storeLobby.isInLobby,
	game: () => storeGame.inMatch,
	profile: () => storeAuth.isLoggedIn || storeAuth.isGuest,
	stats: () => storeAuth.isLoggedIn || storeAuth.isGuest,
	collection: () => storeAuth.isLoggedIn || storeAuth.isGuest,
	workshop: () => storeAuth.isLoggedIn || storeAuth.isGuest
};

/**
 * Screens safe to restore from localStorage on next login. lobby and game
 * are deliberately excluded — the server re-establishes both on connect
 * (LobbyController::OnOpen resends lobby_joined and match state), and a
 * stale local guess could contradict that.
 */
const PERSISTED_SCREENS = new Set<AppScreen>([
	"main",
	"lobbies",
	"profile",
	"stats",
	"decks",
	"shop",
	"collection",
	"workshop"
]);

/** A screen's veto on leaving it: false keeps the user on the screen. */
export type LeaveGuard = (to: AppScreen) => boolean;

/**
 * @class StoreNavigation
 * @brief Reactive store for screen switching.
 * Uses localStorage to persist the current screen and restore it
 * after a reload, after verifying the login state. Also mirrors every
 * navigation onto `window.history`, so the hardware/gesture back button
 * (mobile Chrome/Safari swipe-back included) moves within the app instead
 * of leaving the page, as long as there's an in-app screen left to return to.
 */
export class StoreNavigation {
	/** The screen currently displayed to the user. */
	current = $state<AppScreen>("main");

	/** The screen initially requested on page load / hard refresh. */
	initialScreen = $state<AppScreen | null>(null);

	/**
	 * A guarded screen the URL asked for before the session existed, so its
	 * guard refused at construction and the deep link could not be applied yet.
	 * Applied once by `applyInitialScreen` after `checkSession()`.
	 */
	deferredScreen = $state<AppScreen | null>(null);

	/** Whether the AuthScreen modal is open, overlaid on top of whatever screen is current. */
	isAuthModalOpen = $state(false);

	/** Which tab the AuthScreen modal should open on. */
	authTab = $state<"login" | "register">("login");

	/** Whether the Settings modal is open, overlaid on top of whatever screen is current. */
	isSettingsOpen = $state(false);

	/** Whether the Verification modal is open, overlaid on top of whatever screen is current. */
	isVerifyModalOpen = $state(false);

	/** Whether the Password-reset modal is open, overlaid on top of whatever screen is current. */
	isResetModalOpen = $state(false);

	/**
	 * An invite code captured off a deep-linked `/invite/<code>` URL, waiting
	 * for a logged-in-or-guest session before it can be consumed (see App.svelte).
	 * Cleared once that consumer picks it up.
	 */
	pendingInviteCode = $state<string | null>(null);

	/**
	 * A 6-digit verification code captured off a deep-linked `/profile/verify/<code>` URL.
	 * Cleared once consumed by App.svelte.
	 */
	pendingVerifyCode = $state<string | null>(null);

	/**
	 * Verification code currently active for auto-submitting in ProfileScreen / VerifyCodeForm.
	 * Cleared once the form completes or is dismissed.
	 */
	activeVerifyCode = $state<string | null>(null);

	/**
	 * A password-reset token captured off a deep-linked `/reset-password/<token>` URL.
	 * Cleared once consumed by App.svelte.
	 */
	pendingResetToken = $state<string | null>(null);

	/**
	 * Password-reset token currently active for the ResetModal. Cleared once
	 * the form completes or the modal is dismissed.
	 */
	activeResetToken = $state<string | null>(null);

	/**
	 * The slot the collection's Avatar section should open on. Set by
	 * `openWardrobe` and consumed by the collection screen.
	 */
	wardrobeSlot = $state<AvatarSlot | null>(null);

	/** Counts `openWardrobe` calls, so an open collection screen sees each one. */
	wardrobeRequest = $state(0);

	/**
	 * @brief Opens the wardrobe: My Collection's Avatar section, optionally
	 * on `slot`.
	 * @param slot The avatar slot to open, or null for the slot list.
	 */
	openWardrobe(slot: AvatarSlot | null = null): boolean {
		// INFO: a refused move (a leave guard, a match) changes nothing.
		if (!this.goto("collection")) return false;
		this.wardrobeSlot = slot;
		this.wardrobeRequest++;
		storeShopSpace.section = "avatar";
		return true;
	}

	/** @brief Reads and clears the slot the Avatar section should open on. */
	consumeWardrobeSlot(): AvatarSlot | null {
		const slot = this.wardrobeSlot;
		this.wardrobeSlot = null;
		return slot;
	}

	/**
	 * Set by HomeScreen's "+ Create Lobby" button right before navigating to
	 * "lobbies", so LobbyBrowse can pop its create modal open on arrival
	 * instead of the button just landing on a bare list. Consumed (and reset)
	 * by LobbyBrowse's own onMount.
	 */
	openCreateLobbyOnArrival = $state(false);

	#screenRestored = false;

	#historyDepth = 0;

	#leaveGuard: LeaveGuard | null = null;

	/** The open in-screen sub-view, or null on the screen's own entry. */
	#view: string | null = null;

	/** The pushed sub-view entries above the screen's own entry. */
	#views = 0;

	/** Restores a screen's sub-view when a back or forward gesture lands on it. */
	#viewRestore: ((view: string | null) => void) | null = null;

	/** Coarse, non-identifying account bucket for analytics segmentation. */
	get #accountType(): "registered" | "guest" | "anonymous" {
		if (storeAuth.isLoggedIn) return "registered";
		if (storeAuth.isGuest) return "guest";
		return "anonymous";
	}

	constructor(initialPath?: string) {
		// A hard refresh/deep link lands the browser on a URL (e.g. `/browse`)
		// before this store exists. Resolve it back to a screen so the
		// `replaceState` below writes a URL that matches what's shown, instead
		// of unconditionally rewriting it to "/" and showing Home. Falls
		// through to the "main" default (silently) if the path isn't ours or
		// the resolved screen's guard rejects it — same stale-state guard the
		// back/forward gesture already goes through.
		const path = initialPath ?? (typeof window !== "undefined" ? window.location.pathname : "/");

		const inviteMatch = path.match(INVITE_PATH);
		if (inviteMatch) {
			this.pendingInviteCode = inviteMatch[1].toUpperCase();
		}

		const verifyMatch = path.match(VERIFY_PATH);
		if (verifyMatch) {
			this.pendingVerifyCode = verifyMatch[1];
		}

		const resetMatch = path.match(RESET_PATH);
		if (resetMatch) {
			this.pendingResetToken = resetMatch[1];
		}

		const deepLinkedScreen = screenForPath(path);
		this.initialScreen = deepLinkedScreen;
		if (deepLinkedScreen) {
			const guard = SCREEN_GUARDS[deepLinkedScreen];
			if (!guard || guard()) {
				this.current = deepLinkedScreen;
			} else {
				// INFO: the guard depends on the session, which is restored
				// after this store is built; remember the link and retry then.
				this.deferredScreen = deepLinkedScreen;
			}
		}

		// Seed the entry the browser already loaded with the app's state shape,
		// instead of leaving it `null`. Without this, the first back gesture
		// after any in-app navigation lands on that `null` entry, the app would
		// have nothing to restore from and the *next* back would skip straight
		// past the app (closing the tab/going to the real previous page).
		if (typeof window !== "undefined") {
			// A reload keeps the entries below it, so keep counting from them.
			const seeded = window.history.state as HistoryState | null;
			this.#historyDepth = seeded?.depth ?? 0;
			// A reload on a view entry reopens that view.
			if (seeded && redirectScreen(seeded.screen) === this.current) {
				this.#view = seeded.view ?? null;
				this.#views = seeded.views ?? 0;
			}
			window.history.replaceState(
				this.#historyState,
				"",
				pathForScreen(this.current) + (window.location?.search ?? "")
			);
			window.addEventListener("popstate", this.#onPopState);
		}

		ws.onOpen(() => {
			if (this.#screenRestored) return;
			this.#screenRestored = true;

			if (
				this.initialScreen === "game" ||
				this.initialScreen === "lobby" ||
				this.current === "game" ||
				this.current === "lobby" ||
				storeLobby.isInLobby ||
				storeGame.inMatch ||
				localStorage.getItem("lobby_code")
			) {
				return;
			}

			const storedScreen = localStorage.getItem("currentScreen");
			if (!storedScreen) return;
			const localScreen = PATH_REDIRECTS[`/${storedScreen}`] ?? storedScreen;
			if (!storeAuth.isLoggedIn) {
				localStorage.removeItem("currentScreen");
				return;
			}
			if (!PERSISTED_SCREENS.has(localScreen as AppScreen)) {
				localStorage.removeItem("currentScreen");
				return;
			}

			this.goto(localScreen as AppScreen);
		});
	}

	get #historyState(): HistoryState {
		return {
			screen: this.current,
			authModalOpen: this.isAuthModalOpen,
			authTab: this.authTab,
			settingsOpen: this.isSettingsOpen,
			verifyModalOpen: this.isVerifyModalOpen,
			resetModalOpen: this.isResetModalOpen,
			depth: this.#historyDepth,
			view: this.#view ?? undefined,
			views: this.#views
		};
	}

	#pushHistory(): void {
		this.#historyDepth++;
		window.history.pushState(this.#historyState, "", pathForScreen(this.current));
	}

	/** Restores a screen/modal state popped off `window.history` by a back or
	 *  forward gesture, after re-validating it against live app state. */
	#onPopState = (event: PopStateEvent): void => {
		const state = event.state as HistoryState | null;
		if (!state) return;
		this.#historyDepth = state.depth ?? 0;

		const from = this.current;
		const to = redirectScreen(state.screen);

		// Backing out of an in-progress match isn't a plain screen swap, it's
		// the same exit a player triggers by pressing "Leave"/"Return to
		// Lobby": the match is still tracked server-side (bots/other players,
		// quit_deletes_match/save_state rules) and needs the real leave flow,
		// not just a client-side jump to whatever the game screen sits on top
		// of in the lobby/lobbies stack.
		if (from === "game" && to === "lobby") {
			const matchRunning = storeGame.inMatch && storeGame.state?.is_over !== true;
			if (matchRunning) {
				storeGame.quitMatch();
			} else {
				storeGame.returnToLobby();
			}
			return;
		}

		if (this.#leaveGuard && !this.#leaveGuard(to)) {
			this.#pushHistory();
			return;
		}

		// The popped-to screen's backing state (lobby membership, an active
		// match, an auth session) may have gone away since this history entry
		// was pushed. Landing on it anyway would render a broken screen, so
		// disregard the gesture: re-assert the current entry, cancelling the
		// browser's own pop, instead of applying an invalid destination.
		const guard = SCREEN_GUARDS[to];
		if (guard && !guard()) {
			this.#pushHistory();
			return;
		}

		applyRedirect(state.screen);
		this.current = to;
		this.isAuthModalOpen = state.authModalOpen;
		this.authTab = state.authTab;
		this.isSettingsOpen = state.settingsOpen;
		this.isVerifyModalOpen = state.verifyModalOpen ?? false;
		this.isResetModalOpen = state.resetModalOpen ?? false;
		this.#restoreView(from, to, state);
		if (PERSISTED_SCREENS.has(to)) {
			localStorage.setItem("currentScreen", to);
		}
	};

	/** The open in-screen sub-view key, or null on the screen's own entry. */
	get currentView(): string | null {
		return this.#view;
	}

	/**
	 * Applies the sub-view the gesture landed on, after the screen itself was
	 * accepted. A move between screens adopts the entry's view and depth
	 * without a callback, since the incoming screen is not mounted yet.
	 */
	#restoreView(from: AppScreen, to: AppScreen, state: HistoryState): void {
		this.#views = state.views ?? 0;
		const view = state.view ?? null;
		if (to !== from) {
			// INFO: the incoming screen mounts after this and reads `currentView`.
			this.#view = view;
			return;
		}
		if (view === this.#view) return;
		this.#view = view;
		this.#viewRestore?.(view);
	}

	/** Set or clear the guard the current screen puts on leaving it. */
	setLeaveGuard(guard: LeaveGuard | null): void {
		this.#leaveGuard = guard;
	}

	/**
	 * @brief Registers how the current screen restores the sub-view its history
	 * entries carry, or clears the handler on unmount.
	 */
	setViewRestore(restore: ((view: string | null) => void) | null): void {
		this.#viewRestore = restore;
	}

	/**
	 * @brief Opens a view inside the current screen (a deck detail): pushes a
	 * history entry, so the back gesture closes the view instead of leaving the
	 * screen.
	 * @param view Key the screen uses to reopen this view on a back/forward move.
	 */
	pushView(view: string): void {
		if (typeof window === "undefined") return;
		this.#view = view;
		this.#views++;
		this.#historyDepth++;
		window.history.pushState(this.#historyState, "", pathForScreen(this.current));
	}

	/**
	 * @brief Swaps the open view without adding an entry, for a move Back must
	 * not revisit (saving opens the saved deck in place of the editor).
	 */
	replaceView(view: string): void {
		if (typeof window === "undefined") return;
		if (this.#views === 0) {
			this.pushView(view);
			return;
		}
		this.#view = view;
		window.history.replaceState(this.#historyState, "", pathForScreen(this.current));
	}

	/** @brief Consumes the open view's entry, as its own Back control does. */
	closeView(): void {
		if (typeof window === "undefined" || this.#views === 0) return;
		window.history.back();
	}

	/** @brief Consumes every view entry, back to the screen's own entry. */
	closeViews(): void {
		if (typeof window === "undefined" || this.#views === 0) return;
		window.history.go(-this.#views);
	}

	/**
	 * @brief Changes the current screen, refusing when its backing state is
	 * absent.
	 *
	 * Applies the same SCREEN_GUARDS check #onPopState already runs on a
	 * back/forward gesture. Without this, a stale localStorage restore or a
	 * caller passing a screen the app isn't actually in (no active lobby, no
	 * live match) could land on a dead screen with no way out — the exact
	 * corrupted-relogin symptom this fixes.
	 * @param options.replace Swap the current history entry (same depth)
	 * instead of pushing one, for tab-like moves such as Shop ⇄ My Collection.
	 * @returns True if the navigation was applied, false if a guard refused it.
	 */
	goto(requested: AppScreen, { replace = false }: { replace?: boolean } = {}): boolean {
		const screen = redirectScreen(requested);
		if (screen === this.current) {
			applyRedirect(requested);
			return true;
		}
		if (this.#leaveGuard && !this.#leaveGuard(screen)) return false;

		const guard = SCREEN_GUARDS[screen];
		if (guard && !guard()) return false;

		applyRedirect(requested);

		if (screen === "game") {
			this.closeVerifyModal();
		}

		// INFO: a new screen always opens on its own base view.
		this.#view = null;
		this.#views = 0;
		this.current = screen;
		if (PERSISTED_SCREENS.has(screen)) {
			localStorage.setItem("currentScreen", screen);
		}
		storeAnalytics.track("screen_view", {
			screen,
			account_type: this.#accountType,
			locale: storeI18n.locale
		});
		if (replace) {
			window.history.replaceState(this.#historyState, "", pathForScreen(this.current));
		} else {
			this.#pushHistory();
		}
		return true;
	}

	/**
	 * @brief Re-applies the screen the URL requested on load, once the session
	 * is known.
	 *
	 * A deep link to a guarded screen (e.g. `/wardrobe`) is resolved in the
	 * constructor before the auth session has been restored, so its guard
	 * refuses and the requested screen is only remembered on `deferredScreen`.
	 * Calling this after `checkSession()` lands on it; the same guard still
	 * applies, so an anonymous visitor stays on `main`.
	 */
	applyInitialScreen(): void {
		const initial = this.deferredScreen;
		if (!initial) return;
		this.deferredScreen = null;
		if (this.current !== initial) this.goto(initial);
	}

	/**
	 * @brief Opens the auth modal on top of the current screen.
	 * Pushed as its own `window.history` entry, so a back gesture closes the
	 * modal instead of leaving the screen underneath it.
	 * @param tab Tab the modal should start on. Defaults to "login".
	 */
	gotoAuth(tab: "login" | "register" = "login"): void {
		this.authTab = tab;
		this.isAuthModalOpen = true;
		this.#pushHistory();
	}

	/**
	 * @brief Closes the auth modal, leaving the current screen untouched.
	 * Replaces (rather than pushes) the `window.history` entry `gotoAuth`
	 * pushed to open it, so a later back gesture returns to whatever was
	 * current before the modal opened instead of re-opening it.
	 */
	closeAuthModal(): void {
		if (!this.isAuthModalOpen) return;
		this.isAuthModalOpen = false;
		window.history.replaceState(this.#historyState, "", pathForScreen(this.current));
	}

	/**
	 * @brief Returns to the previous screen, mirroring the back gesture.
	 * With no in-app entry to return to (a deep link or reload opened this
	 * screen), goes to Home instead of leaving the app.
	 */
	back(): void {
		if (this.#historyDepth > 0) window.history.back();
		else this.goto("main");
	}

	/**
	 * @brief Opens the Settings modal on top of the current screen.
	 * Pushed as its own history entry, so a back gesture closes it instead of
	 * leaving the screen underneath it — same pattern as gotoAuth.
	 */
	openSettings(): void {
		this.isSettingsOpen = true;
		this.#pushHistory();
	}

	/**
	 * @brief Closes the Settings modal, leaving the current screen untouched.
	 * Replaces (rather than pushes) the history entry openSettings pushed.
	 */
	closeSettings(): void {
		if (!this.isSettingsOpen) return;
		this.isSettingsOpen = false;
		window.history.replaceState(this.#historyState, "", pathForScreen(this.current));
	}

	/**
	 * @brief Opens the Verification modal on top of the current screen.
	 * Pushed as its own `window.history` entry, so a back gesture closes the
	 * modal instead of leaving the screen underneath it.
	 */
	openVerifyModal(): void {
		this.isVerifyModalOpen = true;
		if (typeof window !== "undefined") {
			this.#pushHistory();
		}
	}

	/**
	 * @brief Closes the Verification modal, leaving the current screen untouched.
	 * Replaces (rather than pushes) the `window.history` entry openVerifyModal
	 * pushed to open it, so a later back gesture returns to whatever was
	 * current before the modal opened instead of re-opening it.
	 */
	closeVerifyModal(): void {
		if (!this.isVerifyModalOpen) return;
		this.isVerifyModalOpen = false;
		if (typeof window !== "undefined") {
			window.history.replaceState(this.#historyState, "", pathForScreen(this.current));
		}
	}

	/**
	 * @brief Opens the Password-reset modal on top of the current screen.
	 * Pushed as its own `window.history` entry, so a back gesture closes the
	 * modal instead of leaving the screen underneath it.
	 */
	openResetModal(): void {
		this.isResetModalOpen = true;
		if (typeof window !== "undefined") {
			this.#pushHistory();
		}
	}

	/**
	 * @brief Closes the Password-reset modal, leaving the current screen untouched.
	 * Replaces (rather than pushes) the `window.history` entry openResetModal
	 * pushed to open it, so a later back gesture returns to whatever was
	 * current before the modal opened instead of re-opening it.
	 */
	closeResetModal(): void {
		if (!this.isResetModalOpen) return;
		this.isResetModalOpen = false;
		if (typeof window !== "undefined") {
			window.history.replaceState(this.#historyState, "", pathForScreen(this.current));
		}
	}
}

export const storeNavigation = new StoreNavigation();
