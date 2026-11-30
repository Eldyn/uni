// The Workshop store: request shapes for every route, the feature-off 404 and
// the upload transport's headers and progress.

import { beforeEach, describe, expect, it, vi } from "vitest";
import { StoreWorkshop, newRequestId } from "$stores/workshopStore.svelte";
import type { WorkshopMod } from "$stores/workshopStore.svelte";

global.fetch = vi.fn();

const UUID = /^[0-9a-f]{8}-[0-9a-f]{4}-4[0-9a-f]{3}-[89ab][0-9a-f]{3}-[0-9a-f]{12}$/i;

const MOD: WorkshopMod = {
	mod_id: "eldyn:cards",
	version: "1.0.0",
	visibility: "public",
	status: "published",
	bundle_bytes: 2048,
	updated_s: 1_760_000_000,
	published_s: 1_760_000_100,
	entitlement_required: false,
	owned: true,
	players: 0,
	name: "Cards Deluxe",
	summary: "",
	author: { username: "eldyn" },
	credits: null,
	capsule_url: null,
	tags: []
};

function jsonResponse(body: unknown, status = 200): Response {
	return new Response(JSON.stringify(body), { status });
}

/** One recorded XMLHttpRequest, driven by the test. */
class FakeXhr {
	static instances: FakeXhr[] = [];

	method = "";
	url = "";
	withCredentials = false;
	headers: Record<string, string> = {};
	status = 0;
	responseText = "";
	body: Blob | null = null;
	upload: { onprogress: ((event: ProgressEvent) => void) | null } = { onprogress: null };
	onload: (() => void) | null = null;
	onerror: (() => void) | null = null;

	constructor() {
		FakeXhr.instances.push(this);
	}

	open(method: string, url: string): void {
		this.method = method;
		this.url = url;
	}

	setRequestHeader(name: string, value: string): void {
		this.headers[name] = value;
	}

	send(body: Blob): void {
		this.body = body;
	}

	progress(loaded: number, total: number): void {
		this.upload.onprogress?.({
			lengthComputable: true,
			loaded,
			total
		} as ProgressEvent);
	}

	respond(status: number, body: unknown): void {
		this.status = status;
		this.responseText = typeof body === "string" ? body : JSON.stringify(body);
		this.onload?.();
	}
}

describe("StoreWorkshop", () => {
	let store: StoreWorkshop;

	beforeEach(() => {
		vi.resetAllMocks();
		FakeXhr.instances = [];
		vi.stubGlobal("XMLHttpRequest", FakeXhr);
		store = new StoreWorkshop();
	});

	describe("acquireWorkshopMod", () => {
		it("posts the acquire route and patches the list row in place", async () => {
			store.mods = [{ ...MOD, owned: false }];
			vi.mocked(fetch).mockResolvedValueOnce(
				jsonResponse({ schema: 2, mod_id: "eldyn:cards", owned: true, players: 4 })
			);

			const result = await store.acquireWorkshopMod("eldyn:cards");

			expect(vi.mocked(fetch).mock.calls[0][0]).toBe("/workshop/mods/eldyn%3Acards/acquire");
			expect(vi.mocked(fetch).mock.calls[0][1]).toMatchObject({ method: "POST" });
			expect(result).toMatchObject({ ok: true, data: { owned: true, players: 4 } });
			expect(store.mods[0]).toMatchObject({ owned: true, players: 4 });
			expect(fetch).toHaveBeenCalledTimes(1);
		});

		it("leaves the list alone when the server refuses", async () => {
			store.mods = [{ ...MOD, owned: false }];
			vi.mocked(fetch).mockResolvedValueOnce(new Response(null, { status: 500 }));

			const result = await store.acquireWorkshopMod("eldyn:cards");

			expect(result.ok).toBe(false);
			expect(store.mods[0].owned).toBe(false);
		});
	});

	describe("listWorkshopMods", () => {
		it("reads GET /workshop/mods with the session cookie and fills the list", async () => {
			vi.mocked(fetch).mockResolvedValueOnce(jsonResponse({ mods: [MOD] }));

			const result = await store.listWorkshopMods();

			expect(fetch).toHaveBeenCalledWith("/workshop/mods", {
				credentials: "include",
				headers: { "Content-Type": "application/json" }
			});
			expect(result).toEqual({ ok: true, data: [MOD] });
			expect(store.mods).toEqual([MOD]);
			expect(store.status).toBe("ready");
			expect(store.available).toBe(true);
		});

		it("shows the feature-off 404 as unavailable", async () => {
			vi.mocked(fetch).mockResolvedValueOnce(new Response(null, { status: 404 }));

			const result = await store.listWorkshopMods();

			expect(result).toMatchObject({ ok: false, code: "unavailable" });
			expect(store.status).toBe("unavailable");
			expect(store.available).toBe(false);
		});

		it("reads the named disabled answer as unavailable too", async () => {
			vi.mocked(fetch).mockResolvedValueOnce(jsonResponse({ error: "disabled" }, 404));

			const result = await store.listWorkshopMods();

			expect(result).toMatchObject({ ok: false, code: "unavailable" });
			expect(store.status).toBe("unavailable");
			expect(store.available).toBe(false);
		});

		it("shows a guest 403 as the guest state", async () => {
			vi.mocked(fetch).mockResolvedValueOnce(
				jsonResponse({ error: "guest", detail: "a full account is required" }, 403)
			);

			const result = await store.listWorkshopMods();

			expect(result).toMatchObject({ ok: false, code: "guest" });
			expect(store.status).toBe("guest");
		});

		it("shows a 401 as the session-expired state", async () => {
			vi.mocked(fetch).mockResolvedValueOnce(new Response(null, { status: 401 }));

			const result = await store.listWorkshopMods();

			expect(result).toMatchObject({ ok: false, code: "unauthorized" });
			expect(store.status).toBe("unauthorized");
		});

		it("rejects a malformed body without filling the list", async () => {
			vi.mocked(fetch).mockResolvedValueOnce(jsonResponse({ mods: [{ mod_id: 3 }] }));

			const result = await store.listWorkshopMods();

			expect(result).toMatchObject({ ok: false, code: "server" });
			expect(store.status).toBe("error");
			expect(store.mods).toEqual([]);
		});
	});

	describe("getWorkshopMod", () => {
		it("reads the detail with its versions", async () => {
			vi.mocked(fetch).mockResolvedValueOnce(
				jsonResponse({
					...MOD,
					versions: [
						{
							version: "1.0.0",
							bundle_hash: "abc",
							bundle_bytes: 2048,
							created_s: 1_760_000_000
						}
					]
				})
			);

			const result = await store.getWorkshopMod("eldyn:cards");

			expect(fetch).toHaveBeenCalledWith("/workshop/mods/eldyn%3Acards", {
				credentials: "include",
				headers: { "Content-Type": "application/json" }
			});
			expect(result.ok).toBe(true);
			if (result.ok) expect(result.data.versions).toHaveLength(1);
		});

		it("answers not_found for a 404 once the feature proved itself", async () => {
			vi.mocked(fetch)
				.mockResolvedValueOnce(jsonResponse({ mods: [] }))
				.mockResolvedValueOnce(new Response(null, { status: 404 }));

			await store.listWorkshopMods();
			const result = await store.getWorkshopMod("eldyn:cards");

			expect(result).toMatchObject({ ok: false, code: "not_found" });
		});

		it("answers unavailable for a 404 before any route answered", async () => {
			vi.mocked(fetch).mockResolvedValueOnce(new Response(null, { status: 404 }));

			const result = await store.getWorkshopMod("eldyn:cards");

			expect(result).toMatchObject({ ok: false, code: "unavailable" });
		});
	});

	describe("uploadWorkshopMod", () => {
		it("sends the raw file as POST with the request id header and reports progress", async () => {
			const form = new StoreWorkshop();
			const file = new File(["{}"], "pack.json", { type: "application/json" });
			const seen: number[] = [];
			const pending = form.uploadWorkshopMod(file, "req-1", (progress) =>
				seen.push(progress.percent)
			);

			const xhr = FakeXhr.instances[0];
			expect(xhr.method).toBe("POST");
			expect(xhr.url).toBe("/workshop/mods");
			expect(xhr.withCredentials).toBe(true);
			expect(xhr.headers["X-Request-Id"]).toBe("req-1");
			expect(xhr.headers["Content-Type"]).toBe("application/json");
			expect(xhr.body).toBe(file);

			xhr.progress(5, 10);
			xhr.respond(201, MOD);

			await expect(pending).resolves.toEqual({ ok: true, data: MOD });
			expect(seen).toEqual([50]);
			expect(form.available).toBe(true);
		});

		it("maps 409 exists, 413 quota and 422 invalid_bundle", async () => {
			const answers: Array<[number, string]> = [
				[409, "exists"],
				[413, "quota"],
				[422, "invalid_bundle"]
			];

			for (const [status, code] of answers) {
				const form = new StoreWorkshop();
				const pending = form.uploadWorkshopMod(new File(["{}"], "a.json"), "req");
				FakeXhr.instances[FakeXhr.instances.length - 1].respond(status, {
					error: code,
					detail: "why"
				});
				await expect(pending).resolves.toMatchObject({
					ok: false,
					code,
					detail: "why"
				});
			}
		});

		it("answers unavailable for the feature-off 404", async () => {
			const form = new StoreWorkshop();
			const pending = form.uploadWorkshopMod(new File(["{}"], "a.json"), "req");
			FakeXhr.instances[0].respond(404, "");
			await expect(pending).resolves.toMatchObject({ ok: false, code: "unavailable" });
		});

		it("answers network when the transport fails", async () => {
			const form = new StoreWorkshop();
			const pending = form.uploadWorkshopMod(new File(["{}"], "a.json"), "req");
			FakeXhr.instances[0].onerror?.();
			await expect(pending).resolves.toMatchObject({ ok: false, code: "network" });
		});
	});

	it("sends a new version as PUT on the mod's path", async () => {
		const form = new StoreWorkshop();
		const file = new File(["{}"], "a.json");
		const pending = form.uploadWorkshopVersion("eldyn:cards", file, "req-2");
		const xhr = FakeXhr.instances[0];

		expect(xhr.method).toBe("PUT");
		expect(xhr.url).toBe("/workshop/mods/eldyn%3Acards");
		expect(xhr.headers["X-Request-Id"]).toBe("req-2");
		expect(xhr.body).toBe(file);

		xhr.respond(200, MOD);
		await pending;
	});

	it("posts the visibility as {visibility}", async () => {
		vi.mocked(fetch).mockResolvedValueOnce(
			jsonResponse({ mod_id: "eldyn:cards", visibility: "friends" })
		);

		await store.setWorkshopVisibility("eldyn:cards", "friends");

		expect(fetch).toHaveBeenCalledWith("/workshop/mods/eldyn%3Acards/visibility", {
			method: "POST",
			credentials: "include",
			headers: { "Content-Type": "application/json" },
			body: JSON.stringify({ visibility: "friends" })
		});
	});

	it("posts the whitelist as usernames", async () => {
		vi.mocked(fetch).mockResolvedValueOnce(
			jsonResponse({ mod_id: "eldyn:cards", usernames: ["mia", "sam"] })
		);

		await store.setWorkshopAccess("eldyn:cards", ["mia", "sam"]);

		expect(fetch).toHaveBeenCalledWith("/workshop/mods/eldyn%3Acards/access", {
			method: "POST",
			credentials: "include",
			headers: { "Content-Type": "application/json" },
			body: JSON.stringify({ usernames: ["mia", "sam"] })
		});
	});

	it("searches players by name without an id in the reply", async () => {
		vi.mocked(fetch).mockResolvedValueOnce(
			jsonResponse({ results: [{ username: "sam", display_name: "Sam" }] })
		);

		const result = await store.lookupWorkshopUsers("sa");

		expect(fetch).toHaveBeenCalledWith("/users/lookup?q=sa&limit=8", {
			credentials: "include",
			headers: { "Content-Type": "application/json" }
		});
		expect(result).toEqual({ ok: true, data: [{ username: "sam", display_name: "Sam" }] });
	});

	it("deletes over DELETE and drops the mod from the list", async () => {
		vi.mocked(fetch)
			.mockResolvedValueOnce(jsonResponse({ mods: [MOD] }))
			.mockResolvedValueOnce(jsonResponse({ mod_id: "eldyn:cards", deleted: true }));
		await store.listWorkshopMods();

		const result = await store.deleteWorkshopMod("eldyn:cards");

		expect(fetch).toHaveBeenLastCalledWith("/workshop/mods/eldyn%3Acards", {
			method: "DELETE",
			credentials: "include",
			headers: { "Content-Type": "application/json" }
		});
		expect(result.ok).toBe(true);
		expect(store.mods).toEqual([]);
	});

	it("mints a fresh, short request id for each attempt", () => {
		const first = newRequestId();
		const second = newRequestId();

		expect(first).toMatch(UUID);
		expect(second).not.toBe(first);
		expect(first.length).toBeLessThanOrEqual(128);
	});

	it("reset clears the list, the status and the feature probe", async () => {
		vi.mocked(fetch).mockResolvedValueOnce(jsonResponse({ mods: [MOD] }));
		await store.listWorkshopMods();

		store.reset();

		expect(store.mods).toEqual([]);
		expect(store.status).toBe("idle");
		expect(store.failure).toBeNull();
	});
});
