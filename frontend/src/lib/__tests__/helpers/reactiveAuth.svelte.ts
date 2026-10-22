/**
 * @file reactiveAuth.svelte.ts
 * @brief Reactive stand-in for `storeAuth` in component tests.
 *
 * App keys its session hydration off `storeAuth`, so the test double must be
 * signal-backed: a plain object would never re-run the effect when the
 * identity changes.
 */

import { vi } from "vitest";

const state = $state({
	username: "eldyn",
	avatar: "",
	isLoggedIn: false,
	isGuest: false,
	emailVerified: false,
	isLoading: false
});

export const authMock = {
	get username(): string {
		return state.username;
	},
	set username(value: string) {
		state.username = value;
	},
	get avatar(): string {
		return state.avatar;
	},
	set avatar(value: string) {
		state.avatar = value;
	},
	get isLoggedIn(): boolean {
		return state.isLoggedIn;
	},
	set isLoggedIn(value: boolean) {
		state.isLoggedIn = value;
	},
	get isGuest(): boolean {
		return state.isGuest;
	},
	set isGuest(value: boolean) {
		state.isGuest = value;
	},
	get emailVerified(): boolean {
		return state.emailVerified;
	},
	set emailVerified(value: boolean) {
		state.emailVerified = value;
	},
	get isLoading(): boolean {
		return state.isLoading;
	},
	set isLoading(value: boolean) {
		state.isLoading = value;
	},
	checkSession: vi.fn().mockResolvedValue(false),
	onLoggedOut: vi.fn(() => () => {}),
	onBeforeLogout: vi.fn(() => () => {}),
	logout: vi.fn().mockResolvedValue(undefined)
};

/** @brief Restores the default signed-out identity between tests. */
export function resetReactiveAuth(): void {
	state.username = "eldyn";
	state.avatar = "";
	state.isLoggedIn = false;
	state.isGuest = false;
	state.emailVerified = false;
	state.isLoading = false;
	authMock.checkSession.mockReset().mockResolvedValue(false);
	authMock.onLoggedOut.mockReset().mockReturnValue(() => {});
	authMock.onBeforeLogout.mockReset().mockReturnValue(() => {});
	authMock.logout.mockReset().mockResolvedValue(undefined);
}
