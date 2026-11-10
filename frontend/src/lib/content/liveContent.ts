import { installContent, parseContent } from "$lib/avatar/catalogue";
import { ZodError, z } from "zod";
import { createIndexedDbContentBackend, type ContentBackend } from "./contentStore";
import { gateContent } from "./gate";
import { setServerTime } from "./serverClock";
import { storeContentUpdate, type ContentUpdateStore } from "$lib/stores/contentUpdate.svelte";

declare const __APP_VERSION__: string;

const CATALOGUE_URL = "/content/catalogue";
const CHECK_INTERVAL_MS = 10 * 60 * 1000;
const DEFAULT_IDB_BUDGET_MS = 300;
/** INFO: the bundled catalogue carries no stamp, so it counts as version 0. */
const BUNDLED_CONTENT_VERSION = 0;

const CatalogueResponseSchema = z.looseObject({
	content_version: z.number().int().nonnegative(),
	server_time: z.number().optional(),
	catalogue: z.unknown(),
	rules: z.unknown()
});

export interface LiveContentDeps {
	backend: ContentBackend;
	update: ContentUpdateStore;
	fetch: typeof fetch;
	appVersion: string;
	idbBudgetMs: number;
	/** The page whose `visibilitychange` triggers a check. */
	visibilityTarget?: Document;
}

export interface LiveContent {
	/** The content version running in this session; 0 is the bundled one. */
	readonly installedVersion: number;
	/** Install a cached version above the bundled one. Never throws. */
	install(): Promise<void>;
	/** Ask the server for newer content; stores and announces, never installs. */
	check(): Promise<void>;
	/** Check on `visibilitychange` to visible and every ten minutes. */
	start(): () => void;
}

function withinBudget<T>(work: Promise<T>, budgetMs: number): Promise<T | undefined> {
	return new Promise((resolve) => {
		const timer = setTimeout(() => resolve(undefined), budgetMs);
		work.then(
			(value) => {
				clearTimeout(timer);
				resolve(value);
			},
			() => {
				clearTimeout(timer);
				resolve(undefined);
			}
		);
	});
}

export function createLiveContent(deps: LiveContentDeps): LiveContent {
	let installedVersion = BUNDLED_CONTENT_VERSION;
	let knownVersion = BUNDLED_CONTENT_VERSION;
	let lastEtag: string | null = null;
	let inFlight: Promise<void> | null = null;

	async function install(): Promise<void> {
		const stored = await withinBudget(deps.backend.read(), deps.idbBudgetMs);
		if (!stored) return;
		lastEtag = stored.etag;
		knownVersion = Math.max(knownVersion, stored.contentVersion);
		if (stored.contentVersion <= installedVersion) return;
		try {
			installContent(gateContent(stored, deps.appVersion));
			installedVersion = stored.contentVersion;
		} catch (error) {
			if (!(error instanceof ZodError)) console.warn("live content install failed", error);
		}
	}

	async function fetchAndStore(): Promise<void> {
		const headers = new Headers();
		if (lastEtag) headers.set("If-None-Match", lastEtag);
		const response = await deps.fetch(CATALOGUE_URL, { headers });
		if (response.status !== 200) return;
		const body = CatalogueResponseSchema.parse(await response.json());
		if (body.server_time !== undefined) setServerTime(body.server_time);
		if (body.content_version <= Math.max(installedVersion, knownVersion)) return;
		parseContent(gateContent(body, deps.appVersion));
		const etag = response.headers.get("ETag");
		await deps.backend.write({
			contentVersion: body.content_version,
			etag,
			catalogue: body.catalogue,
			rules: body.rules
		});
		knownVersion = body.content_version;
		lastEtag = etag;
		deps.update.announce(body.content_version);
	}

	function check(): Promise<void> {
		inFlight ??= fetchAndStore()
			.catch(() => {
				// INFO: offline, a server error or a bad document keeps current content.
			})
			.finally(() => {
				inFlight = null;
			});
		return inFlight;
	}

	function start(): () => void {
		const target = deps.visibilityTarget ?? document;
		const onVisibility = () => {
			if (target.visibilityState === "visible") void check();
		};
		target.addEventListener("visibilitychange", onVisibility);
		const timer = setInterval(() => void check(), CHECK_INTERVAL_MS);
		return () => {
			target.removeEventListener("visibilitychange", onVisibility);
			clearInterval(timer);
		};
	}

	return {
		get installedVersion() {
			return installedVersion;
		},
		install,
		check,
		start
	};
}

/**
 * Bootstrap entry: install cached live content before the app mounts, then
 * watch the server in the background. Never throws and never delays mount by
 * more than the storage budget.
 */
export async function initLiveContent(): Promise<void> {
	try {
		const live = createLiveContent({
			backend: createIndexedDbContentBackend(),
			update: storeContentUpdate,
			fetch: (input, init) => fetch(input, init),
			appVersion: typeof __APP_VERSION__ === "string" ? __APP_VERSION__ : "0.0.0",
			idbBudgetMs: DEFAULT_IDB_BUDGET_MS
		});
		await live.install();
		live.start();
		void live.check();
	} catch (error) {
		console.warn("live content unavailable", error);
	}
}
