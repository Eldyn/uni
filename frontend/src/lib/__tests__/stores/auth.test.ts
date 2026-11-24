import { describe, it, expect, vi, beforeEach } from "vitest";
import { storeAuth } from "$stores/auth.svelte";
import { storeToast } from "$stores/toast.svelte";
import { storeAnalytics } from "$stores/analytics.svelte";

vi.mock("$stores/toast.svelte", () => ({
	storeToast: { success: vi.fn(), error: vi.fn() }
}));

vi.mock("$stores/analytics.svelte", () => ({
	storeAnalytics: { track: vi.fn() }
}));

global.fetch = vi.fn();

describe("auth store", () => {
	beforeEach(() => {
		vi.resetAllMocks();
	});

	it("logs the user in immediately after successful registration", async () => {
		vi.mocked(fetch).mockResolvedValueOnce(
			new Response(JSON.stringify({ status: "ok", username: "newuser", email_verified: false }), {
				status: 200
			})
		);
		const result = await storeAuth.register(
			"newuser",
			"new@example.com",
			"password123",
			"password123"
		);

		// Result should be empty object (no errors)
		expect(Object.keys(result).length).toBe(0);
		expect(storeAuth.isLoggedIn).toBe(true);
		expect(storeAuth.username).toBe("newuser");
		expect(storeAuth.emailVerified).toBe(false);
	});

	it("checkSession sets emailVerified from /auth/me", async () => {
		vi.mocked(fetch).mockResolvedValueOnce(
			new Response(JSON.stringify({ username: "verifieduser", avatar: "", email_verified: true }), {
				status: 200
			})
		);
		const ok = await storeAuth.checkSession();
		expect(ok).toBe(true);
		expect(storeAuth.isLoggedIn).toBe(true);
		expect(storeAuth.username).toBe("verifieduser");
		expect(storeAuth.emailVerified).toBe(true);
	});

	it("checkSession stores the saved privacy mode from /auth/me", async () => {
		localStorage.removeItem("uni_privacy_mode");
		vi.mocked(fetch).mockResolvedValueOnce(
			new Response(JSON.stringify({ username: "streamer", privacy_mode: true }), { status: 200 })
		);
		await storeAuth.checkSession();
		expect(localStorage.getItem("uni_privacy_mode")).toBe("true");
	});

	it("checkSession replaces a stale local privacy mode with the saved one", async () => {
		localStorage.setItem("uni_privacy_mode", "true");
		vi.mocked(fetch).mockResolvedValueOnce(
			new Response(JSON.stringify({ username: "viewer", privacy_mode: false }), { status: 200 })
		);
		await storeAuth.checkSession();
		expect(localStorage.getItem("uni_privacy_mode")).toBe("false");
	});

	it("checkSession keeps the local privacy mode when the server sends none", async () => {
		localStorage.setItem("uni_privacy_mode", "true");
		vi.mocked(fetch).mockResolvedValueOnce(
			new Response(JSON.stringify({ username: "olduser" }), { status: 200 })
		);
		await storeAuth.checkSession();
		expect(localStorage.getItem("uni_privacy_mode")).toBe("true");
	});

	it("login stores the saved privacy mode", async () => {
		localStorage.removeItem("uni_privacy_mode");
		vi.mocked(fetch).mockResolvedValue(
			new Response(JSON.stringify({ status: "ok", username: "streamer", privacy_mode: true }), {
				status: 200
			})
		);
		await storeAuth.login("streamer@example.com", "password123");
		expect(localStorage.getItem("uni_privacy_mode")).toBe("true");
	});

	it("setLoggedOut resets emailVerified to false", () => {
		storeAuth.emailVerified = true;
		storeAuth.isLoggedIn = true;
		storeAuth.setLoggedOut();
		expect(storeAuth.emailVerified).toBe(false);
		expect(storeAuth.isLoggedIn).toBe(false);
	});

	it("registers with a username and password only when sign-up is open", async () => {
		storeAuth.openSignup = true;
		vi.mocked(fetch).mockResolvedValueOnce(
			new Response(JSON.stringify({ status: "ok", username: "betauser", email_verified: true }), {
				status: 200
			})
		);

		const result = await storeAuth.register("betauser", "", "password123", "password123");

		expect(result).toEqual({});
		const [, init] = vi.mocked(fetch).mock.calls[0];
		expect(JSON.parse(String(init?.body))).toEqual({
			username: "betauser",
			password: "password123"
		});
		expect(storeAuth.emailVerified).toBe(true);
		storeAuth.openSignup = false;
	});

	it("logs in by username when sign-up is open", async () => {
		storeAuth.openSignup = true;
		vi.mocked(fetch).mockResolvedValueOnce(
			new Response(JSON.stringify({ status: "ok", username: "betauser", email_verified: true }), {
				status: 200
			})
		);

		const result = await storeAuth.login("betauser", "password123");

		expect(result).toEqual({});
		const [, init] = vi.mocked(fetch).mock.calls[0];
		expect(JSON.parse(String(init?.body))).toEqual({
			username: "betauser",
			password: "password123"
		});
		storeAuth.openSignup = false;
	});

	it("loadOptions keeps sign-up closed when the request fails, then opens it", async () => {
		vi.mocked(fetch).mockRejectedValueOnce(new Error("offline"));
		await storeAuth.loadOptions();
		expect(storeAuth.openSignup).toBe(false);

		vi.mocked(fetch).mockResolvedValueOnce(
			new Response(JSON.stringify({ open_signup: true }), { status: 200 })
		);
		await storeAuth.loadOptions();
		expect(storeAuth.openSignup).toBe(true);
		expect(fetch).toHaveBeenLastCalledWith("/auth/options");

		await storeAuth.loadOptions();
		expect(fetch).toHaveBeenCalledTimes(2);
		storeAuth.openSignup = false;
	});
});
