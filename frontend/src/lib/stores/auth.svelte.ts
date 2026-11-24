/**
 * @file auth.svelte.ts
 * @brief Store for managing authentication, session and validation.
 * Concentrates all the RESTful HTTP calls to the `/auth` module and maps
 * server errors to valid messages for the interface forms.
 */

import {
	validateEmail,
	validatePassword,
	validateUsername,
	validatePasswordMatch
} from "$utils/validation";
import { safeAvatarUrl } from "$utils/safeUrl";
import { storeAnalytics } from "./analytics.svelte";
import { storeNavigation } from "./navigation.svelte";
import { storeToast } from "./toast.svelte";
import { ws } from "./ws.svelte";
import { storeI18n } from "./i18n.svelte";
import * as m from "$lib/paraglide/messages.js";

/**
 * @interface AuthFieldErrors
 * @brief Mapping of the errors for each individual field of the registration/login form.
 */
export interface AuthFieldErrors {
	username?: string;
	email?: string;
	password?: string;
	confirmPassword?: string;
}

/**
 * @class StoreAuth
 * @brief Manages the reactive state of the authenticated user (Username, Avatar).
 */
class StoreAuth {
	/** Username of the currently connected account. */
	username = $state("");
	/** Profile picture or local avatar URL. */
	avatar = $state("");
	/** Flag indicating whether the user holds a valid session. */
	isLoggedIn = $state(false);
	/** True when playing with an ephemeral guest session (no account). */
	isGuest = $state(false);
	/** Flag to show the loading indicators (spinners) during HTTP calls. */
	isLoading = $state(false);
	/** True when the account has verified its email address. */
	emailVerified = $state(false);
	/** True when the server lets players register and log in with a username only. */
	openSignup = $state(false);
	#optionsLoaded = false;
	#beforeLogoutHandlers = new Set<() => void | Promise<void>>();
	#loggedOutHandlers = new Set<() => void>();

	/**
	 * @brief Asks the server whether sign-up is open (username only) and stores the answer.
	 * Runs once; a failed call leaves sign-up closed and may be retried.
	 */
	async loadOptions(): Promise<void> {
		if (this.#optionsLoaded) return;
		try {
			const res = await fetch("/auth/options");
			if (!res.ok) return;
			const data = (await res.json()) as { open_signup?: boolean };
			this.openSignup = data.open_signup === true;
			this.#optionsLoaded = true;
		} catch {
			// INFO: the closed form is the safe default when the server is unreachable
		}
	}

	/**
	 * @brief Called on app startup to restore a pre-existing session.
	 * Leverages the automatic sending of HttpOnly cookies to the `/auth/me` endpoint.
	 * @returns {Promise<boolean>} True if the user is logged in, false otherwise.
	 */
	async checkSession(): Promise<boolean> {
		try {
			// Prefer the prefetch kicked off inline in index.html (runs in parallel
			// with the JS bundle download). Fall back to a fresh request if absent.
			const prefetched = (window as unknown as { __authMe?: Promise<unknown> }).__authMe;
			const data = prefetched
				? await prefetched
				: await fetch("/auth/me", {
						credentials: "include",
						headers: { "Content-Type": "application/json" }
					}).then((res) => (res.ok ? res.json() : null));

			if (data && typeof data === "object") {
				const { username, avatar, email_verified, privacy_mode } = data as {
					username: string;
					avatar?: string;
					email_verified?: boolean;
					privacy_mode?: boolean;
				};
				this.#adoptSavedPrivacyMode(privacy_mode);
				this.#setLoggedIn(username, avatar || "", Boolean(email_verified));
				return true;
			}

			return await this.#restoreGuestSession();
		} catch {
			// INFO: Network failure on boot, open the auth modal, let the user try manually
			storeNavigation.gotoAuth("login");
			return false;
		}
	}

	/**
	 * @brief Restores an ephemeral guest session from the ws_token cookie.
	 * Called only after `/auth/me` found no full account, so a page refresh
	 * (or an invite link opened in a fresh tab) reuses the existing guest
	 * identity instead of `loginAsGuest` minting a brand-new one.
	 * @returns {Promise<boolean>} True if a guest session was restored.
	 */
	async #restoreGuestSession(): Promise<boolean> {
		try {
			const res = await fetch("/auth/guest/me", { credentials: "include" });
			if (!res.ok) return false;

			const { username } = (await res.json()) as { username: string };
			this.username = username;
			this.isGuest = true;
			return true;
		} catch {
			return false;
		}
	}

	/**
	 * @brief Validates the fields client-side and sends the POST registration request.
	 * @param username Desired username.
	 * @param email Email address.
	 * @param password Plaintext password.
	 * @param confirmPassword Password confirmation.
	 * @returns {Promise<AuthFieldErrors>} Object with any errors. If empty, success.
	 */
	async register(
		username: string,
		email: string,
		password: string,
		confirmPassword: string
	): Promise<AuthFieldErrors> {
		const errors: AuthFieldErrors = {};

		const usernameResult = validateUsername(username);
		if (!usernameResult.valid) errors.username = usernameResult.error;

		if (!this.openSignup) {
			const emailResult = validateEmail(email);
			if (!emailResult.valid) errors.email = emailResult.error;
		}

		const passwordResult = validatePassword(password);
		if (!passwordResult.valid) errors.password = passwordResult.error;

		const matchResult = validatePasswordMatch(password, confirmPassword);
		if (!matchResult.valid) errors.confirmPassword = matchResult.error;

		if (Object.keys(errors).length > 0) return errors;

		// --- Server round-trip ---
		this.isLoading = true;
		try {
			const res = await fetch("/auth/register", {
				method: "POST",
				headers: { "Content-Type": "application/json" },
				body: JSON.stringify(
					this.openSignup ? { username, password } : { username, email, password }
				)
			});

			if (res.ok) {
				const body = await res.json();
				this.#setLoggedIn(body.username, "", Boolean(body.email_verified));
				storeAnalytics.track("sign_up");
				storeToast.success(m.auth_toast_registered({}, { locale: storeI18n.locale }));
				return {};
			}

			storeAnalytics.track("auth_error", { method: "register", reason: String(res.status) });

			if (res.status === 409) {
				return { username: m.auth_error_taken({}, { locale: storeI18n.locale }) };
			}
			if (res.status === 422) {
				const body = await res.json().catch(() => ({}));
				return {
					username: body.error ?? m.auth_error_invalid_input({}, { locale: storeI18n.locale })
				};
			}
			// 429: per-IP auth rate limiter (shared across all /auth/* routes).
			if (res.status === 429) {
				const body = await res.json().catch(() => ({}));
				return {
					username: body.error ?? m.auth_error_rate_limited({}, { locale: storeI18n.locale })
				};
			}

			storeToast.error(m.auth_toast_register_failed({}, { locale: storeI18n.locale }));
			return {};
		} catch {
			storeToast.error(m.auth_toast_network_error({}, { locale: storeI18n.locale }));
			return {};
		} finally {
			this.isLoading = false;
		}
	}

	/**
	 * @brief Validates the credentials and attempts to log in to the server.
	 * @param email Entered email, or the username when sign-up is open.
	 * @param password Entered password.
	 * @returns {Promise<AuthFieldErrors>} Object with any errors (e.g. "Incorrect credentials").
	 */
	async login(email: string, password: string): Promise<AuthFieldErrors> {
		const errors: AuthFieldErrors = {};

		if (this.openSignup) {
			if (email.trim().length < 1) {
				errors.email = m.auth_error_bad_credentials({}, { locale: storeI18n.locale });
			}
		} else {
			const emailResult = validateEmail(email);
			if (!emailResult.valid) errors.email = emailResult.error;
		}
		if (password.length < 1) errors.password = "Password is required.";
		if (Object.keys(errors).length > 0) return errors;

		this.isLoading = true;

		try {
			const res = await fetch("/auth/login", {
				method: "POST",
				credentials: "include",
				headers: { "Content-Type": "application/json" },
				body: JSON.stringify(this.openSignup ? { username: email, password } : { email, password })
			});

			if (res.ok) {
				const data = await res.json();
				this.#adoptSavedPrivacyMode(data.privacy_mode);
				this.#setLoggedIn(data.username, data.avatar || "", Boolean(data.email_verified));
				await this.#resyncSocket();
				storeAnalytics.track("login");
				return {};
			}

			storeAnalytics.track("auth_error", { method: "login", reason: String(res.status) });

			// 401 is always "bad credentials", don't leak which field is wrong
			if (res.status === 401) {
				return { email: m.auth_error_bad_credentials({}, { locale: storeI18n.locale }) };
			}

			// 429: per-(email,ip) lockout after repeated failures, or the
			// per-IP auth rate limiter. Surface the server's own message.
			if (res.status === 429) {
				const body = await res.json().catch(() => ({}));
				return {
					email: body.error ?? m.auth_error_rate_limited({}, { locale: storeI18n.locale })
				};
			}

			storeToast.error(m.auth_toast_login_failed({}, { locale: storeI18n.locale }));
			return {};
		} catch {
			storeToast.error(m.auth_toast_network_error({}, { locale: storeI18n.locale }));
			return {};
		} finally {
			this.isLoading = false;
		}
	}

	/**
	 * @brief Starts (or reuses) an ephemeral guest session.
	 * The server issues a generated display name and the ws_token cookie
	 * needed for the WebSocket upgrade; no account is created.
	 * @returns True when a guest session is active.
	 */
	async loginAsGuest(): Promise<boolean> {
		if (this.isGuest && this.username) return true;

		this.isLoading = true;
		try {
			const res = await fetch("/auth/guest", { method: "POST", credentials: "include" });
			if (!res.ok) {
				storeToast.error(m.auth_toast_guest_failed({}, { locale: storeI18n.locale }));
				return false;
			}
			const data = await res.json();
			this.username = data.username;
			this.isGuest = true;
			await this.#resyncSocket();
			storeAnalytics.track("guest_session");
			return true;
		} catch {
			storeToast.error(m.auth_toast_network_error({}, { locale: storeI18n.locale }));
			return false;
		} finally {
			this.isLoading = false;
		}
	}

	/**
	 * @brief Updates the avatar locally (e.g. Blob URL).
	 * @param file The selected image file.
	 * @returns True if the URL was created successfully.
	 */
	updateAvatar(file: File): boolean {
		try {
			const prev = this.avatar;
			this.avatar = URL.createObjectURL(file);
			if (prev.startsWith("blob:")) URL.revokeObjectURL(prev);
			storeToast.success(m.auth_toast_avatar_updated({}, { locale: storeI18n.locale }));
			return true;
		} catch {
			storeToast.error(m.auth_toast_avatar_load_failed({}, { locale: storeI18n.locale }));
			return false;
		}
	}

	/**
	 * @brief Attempts to log out by sending a request and clears the local state.
	 */
	async logout(): Promise<void> {
		// Leave any live match/lobby before the identity changes, so the socket
		// reconnect under the guest identity never lands on a screen waiting
		// for a match that is already gone.
		await this.#runBeforeLogoutHandlers();

		const res = await fetch("/auth/logout", { method: "POST", credentials: "include" });
		if (!res.ok) {
			storeToast.error(m.auth_toast_logout_failed({}, { locale: storeI18n.locale }));
			return;
		}
		this.setLoggedOut();
		await this.#resyncSocket();
		storeAnalytics.track("logout");
		storeNavigation.closeSettings();
		storeNavigation.goto("main");
		storeNavigation.gotoAuth("login");
	}

	/**
	 * @brief Registers a callback fired before the network logout request.
	 *
	 * The session stores use this to leave a running match or lobby while the
	 * old identity is still valid. A registry rather than direct imports keeps
	 * this module free of the store cycles that would otherwise follow.
	 * @returns An unsubscribe function.
	 */
	onBeforeLogout(handler: () => void | Promise<void>): () => void {
		this.#beforeLogoutHandlers.add(handler);
		return () => this.#beforeLogoutHandlers.delete(handler);
	}

	async #runBeforeLogoutHandlers(): Promise<void> {
		for (const handler of this.#beforeLogoutHandlers) {
			try {
				await handler();
			} catch (e) {
				console.error("onBeforeLogout handler failed:", e);
			}
		}
	}

	/**
	 * Login/guest-login rotates the `ws_token` cookie, but an already-open
	 * socket keeps the identity it upgraded with, forces a reconnect so the
	 * next handshake picks up the new cookie (otherwise chat/lobby traffic
	 * keeps going out under the previous guest/account name).
	 */
	async #resyncSocket(): Promise<void> {
		if (!ws.isConnected) return;
		ws.disconnect(1000, "identity changed");
		await ws.connect();
	}

	/**
	 * @brief Makes the saved Streamer/Privacy Mode of the account the local value.
	 *
	 * The server keeps the setting for an account, so a new device or a stale
	 * local value must not override it. The settings toggle and the socket
	 * handshake read the local value. A missing value leaves it unchanged.
	 */
	#adoptSavedPrivacyMode(savedPrivacyMode: unknown): void {
		if (typeof savedPrivacyMode !== "boolean") return;
		if (typeof localStorage === "undefined") return;
		localStorage.setItem("uni_privacy_mode", String(savedPrivacyMode));
	}

	#setLoggedIn(username: string, avatar: string = "", emailVerified: boolean = false): void {
		this.username = username;
		this.avatar = safeAvatarUrl(avatar, window.location.origin);
		this.emailVerified = emailVerified;
		this.isLoggedIn = true;
		this.isGuest = false;
	}

	/**
	 * @brief Registers a callback fired after the session ends.
	 *
	 * A registry rather than direct imports of the session stores: chat.svelte.ts
	 * already imports this module, so importing back would be circular.
	 * @returns An unsubscribe function.
	 */
	onLoggedOut(handler: () => void): () => void {
		this.#loggedOutHandlers.add(handler);
		return () => this.#loggedOutHandlers.delete(handler);
	}

	setLoggedOut(): void {
		this.username = "";
		this.avatar = "";
		this.emailVerified = false;
		this.isLoggedIn = false;
		this.isGuest = false;

		for (const handler of this.#loggedOutHandlers) {
			try {
				handler();
			} catch (e) {
				console.error("onLoggedOut handler failed:", e);
			}
		}
	}
}

export const storeAuth = new StoreAuth();
