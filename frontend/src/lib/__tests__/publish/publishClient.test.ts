import { describe, expect, it, vi } from "vitest";
// @ts-expect-error ESM script helper without type declarations
import { parseArguments, runPublish, runRollback } from "../../../../scripts/lib/publishClient.mjs";

const SHA_ONE = "1".repeat(64);
const SHA_TWO = "2".repeat(64);
const TOKEN = "t".repeat(40);
const BASE = "https://uni.test";

interface Call {
	method: string;
	url: string;
	headers: Record<string, string>;
	body: unknown;
}

function jsonResponse(status: number, body: unknown): Response {
	return new Response(JSON.stringify(body), { status });
}

/** A fetch double: `routes` maps "METHOD path" to a response or a function. */
function fakeServer(routes: Record<string, Response | (() => Response)>) {
	const calls: Call[] = [];
	const fetchImpl = vi.fn(async (url: string, init: RequestInit = {}) => {
		const method = init.method ?? "GET";
		calls.push({
			method,
			url,
			headers: (init.headers ?? {}) as Record<string, string>,
			body: init.body
		});
		const path = url.slice(BASE.length);
		const route = routes[`${method} ${path}`];
		if (!route) return new Response("", { status: 500 });
		return typeof route === "function" ? route() : route.clone();
	});
	return { fetchImpl, calls };
}

function context(overrides: Record<string, unknown> = {}) {
	const lines: string[] = [];
	const errors: string[] = [];
	return {
		lines,
		errors,
		options: {
			url: BASE,
			token: TOKEN,
			bundle: { catalogue: {}, rules: {} },
			assets: new Map([
				[SHA_ONE, "/files/one.png"],
				[SHA_TWO, "/files/two.png"]
			]),
			readFile: () => new TextEncoder().encode("png-bytes"),
			log: (line: string) => lines.push(line),
			logError: (line: string) => errors.push(line),
			...overrides
		}
	};
}

describe("parseArguments", () => {
	it("reads flags and falls back to the environment token", () => {
		const parsed = parseArguments(["--url", BASE, "--activate"], { UNI_PUBLISH_TOKEN: TOKEN });
		expect(parsed).toMatchObject({ url: BASE, activate: true, token: TOKEN, dryRun: false });
	});

	it("knows dry-run and rollback", () => {
		expect(parseArguments(["--dry-run"], {})).toMatchObject({ dryRun: true });
		expect(parseArguments(["--rollback", "--url", BASE], {})).toMatchObject({ rollback: true });
	});

	it("rejects an unknown flag and a flag without its value", () => {
		expect(() => parseArguments(["--nope"], {})).toThrow(/--nope/);
		expect(() => parseArguments(["--url"], {})).toThrow(/--url/);
	});
});

describe("runPublish", () => {
	it("uploads only the assets the server lacks, then stages the bundle", async () => {
		const server = fakeServer({
			[`HEAD /content/a/${SHA_ONE}.png`]: new Response(null, { status: 200 }),
			[`HEAD /content/a/${SHA_TWO}.png`]: new Response(null, { status: 404 }),
			[`PUT /content/admin/a/${SHA_TWO}`]: jsonResponse(201, { sha256: SHA_TWO }),
			"POST /content/admin/versions": jsonResponse(201, { version: 4 })
		});
		const { options, lines } = context({ fetchImpl: server.fetchImpl });

		expect(await runPublish(options)).toBe(0);

		const puts = server.calls.filter((call) => call.method === "PUT");
		expect(puts.map((call) => call.url)).toEqual([`${BASE}/content/admin/a/${SHA_TWO}`]);
		const post = server.calls.find((call) => call.method === "POST");
		expect(JSON.parse(post?.body as string)).toEqual({ catalogue: {}, rules: {} });
		expect(post?.headers.Authorization).toBe(`Bearer ${TOKEN}`);
		expect(lines.join("\n")).toMatch(/version 4/);
		expect(lines.join("\n")).toMatch(/restart/);
	});

	it("sends the bearer token on the asset upload", async () => {
		const server = fakeServer({
			[`HEAD /content/a/${SHA_ONE}.png`]: new Response(null, { status: 404 }),
			[`PUT /content/admin/a/${SHA_ONE}`]: jsonResponse(201, {}),
			"POST /content/admin/versions": jsonResponse(201, { version: 1 })
		});
		const { options } = context({
			fetchImpl: server.fetchImpl,
			assets: new Map([[SHA_ONE, "/files/one.png"]])
		});
		await runPublish(options);
		const put = server.calls.find((call) => call.method === "PUT");
		expect(put?.headers.Authorization).toBe(`Bearer ${TOKEN}`);
	});

	it("prints the server errors on 422 and fails", async () => {
		const server = fakeServer({
			[`HEAD /content/a/${SHA_ONE}.png`]: new Response(null, { status: 200 }),
			[`HEAD /content/a/${SHA_TWO}.png`]: new Response(null, { status: 200 }),
			"POST /content/admin/versions": jsonResponse(422, { errors: ["hero 'x' is bad"] })
		});
		const { options, errors } = context({ fetchImpl: server.fetchImpl });
		expect(await runPublish(options)).toBe(1);
		expect(errors.join("\n")).toContain("hero 'x' is bad");
	});

	it("fails on 401 and on 404 with a hint", async () => {
		for (const [status, hint] of [
			[401, /token/i],
			[404, /UNI_PUBLISH_TOKEN/]
		] as const) {
			const server = fakeServer({
				[`HEAD /content/a/${SHA_ONE}.png`]: new Response(null, { status: 200 }),
				[`HEAD /content/a/${SHA_TWO}.png`]: new Response(null, { status: 200 }),
				"POST /content/admin/versions": new Response("", { status })
			});
			const { options, errors } = context({ fetchImpl: server.fetchImpl });
			expect(await runPublish(options)).toBe(1);
			expect(errors.join("\n")).toMatch(hint);
		}
	});

	it("stops before staging when an asset upload is refused", async () => {
		const server = fakeServer({
			[`HEAD /content/a/${SHA_ONE}.png`]: new Response(null, { status: 404 }),
			[`PUT /content/admin/a/${SHA_ONE}`]: jsonResponse(400, { errors: ["asset is not a PNG"] })
		});
		const { options, errors } = context({
			fetchImpl: server.fetchImpl,
			assets: new Map([[SHA_ONE, "/files/one.png"]])
		});
		expect(await runPublish(options)).toBe(1);
		expect(errors.join("\n")).toContain("asset is not a PNG");
		expect(server.calls.some((call) => call.url.endsWith("/versions"))).toBe(false);
	});

	it("activates the staged version when asked", async () => {
		const server = fakeServer({
			[`HEAD /content/a/${SHA_ONE}.png`]: new Response(null, { status: 200 }),
			"POST /content/admin/versions": jsonResponse(201, { version: 9 }),
			"POST /content/admin/activate": jsonResponse(200, { active: 9, effective: "restart" })
		});
		const { options, lines } = context({
			fetchImpl: server.fetchImpl,
			assets: new Map([[SHA_ONE, "/files/one.png"]]),
			activate: true
		});
		expect(await runPublish(options)).toBe(0);
		const activate = server.calls.find((call) => call.url.endsWith("/activate"));
		expect(JSON.parse(activate?.body as string)).toEqual({ version: 9 });
		expect(lines.join("\n")).toMatch(/activated version 9/i);
		expect(lines.join("\n")).toMatch(/restart/);
	});

	it("does not call the server on a dry run", async () => {
		const server = fakeServer({});
		const { options, lines } = context({ fetchImpl: server.fetchImpl, dryRun: true });
		expect(await runPublish(options)).toBe(0);
		expect(server.fetchImpl).not.toHaveBeenCalled();
		expect(lines.join("\n")).toMatch(/dry run/i);
	});

	it("needs a token and a url for a real run", async () => {
		const server = fakeServer({});
		const noToken = context({ fetchImpl: server.fetchImpl, token: undefined });
		expect(await runPublish(noToken.options)).toBe(1);
		const noUrl = context({ fetchImpl: server.fetchImpl, url: undefined });
		expect(await runPublish(noUrl.options)).toBe(1);
		expect(server.fetchImpl).not.toHaveBeenCalled();
	});
});

describe("runRollback", () => {
	it("posts the rollback and reminds about the restart", async () => {
		const server = fakeServer({
			"POST /content/admin/rollback": jsonResponse(200, { active: 3, effective: "restart" })
		});
		const { options, lines } = context({ fetchImpl: server.fetchImpl });
		expect(await runRollback(options)).toBe(0);
		expect(lines.join("\n")).toMatch(/version 3/);
		expect(lines.join("\n")).toMatch(/restart/);
	});

	it("prints the server errors on 422", async () => {
		const server = fakeServer({
			"POST /content/admin/rollback": jsonResponse(422, { errors: ["no previous version"] })
		});
		const { options, errors } = context({ fetchImpl: server.fetchImpl });
		expect(await runRollback(options)).toBe(1);
		expect(errors.join("\n")).toContain("no previous version");
	});
});
