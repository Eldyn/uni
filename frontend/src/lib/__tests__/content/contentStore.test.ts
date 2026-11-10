import "fake-indexeddb/auto";
import { IDBFactory } from "fake-indexeddb";
import { beforeEach, describe, expect, it } from "vitest";
import {
	createIndexedDbContentBackend,
	createMemoryContentBackend,
	type StoredContent
} from "$lib/content/contentStore";

const record: StoredContent = {
	contentVersion: 4,
	etag: '"cv-4-abc"',
	catalogue: { version: 1 },
	rules: { items: [] }
};

describe.each([
	["memory", () => createMemoryContentBackend()],
	["indexeddb", () => createIndexedDbContentBackend()]
])("%s content backend", (_name, create) => {
	beforeEach(() => {
		globalThis.indexedDB = new IDBFactory();
	});

	it("reads nothing before a write", async () => {
		expect(await create().read()).toBeUndefined();
	});

	it("returns what was written", async () => {
		const backend = create();
		await backend.write(record);
		expect(await backend.read()).toEqual(record);
	});

	it("keeps only the latest write", async () => {
		const backend = create();
		await backend.write(record);
		await backend.write({ ...record, contentVersion: 5 });
		expect((await backend.read())?.contentVersion).toBe(5);
	});

	it("clears the stored content", async () => {
		const backend = create();
		await backend.write(record);
		await backend.clear();
		expect(await backend.read()).toBeUndefined();
	});
});

describe("without IndexedDB", () => {
	it("falls back to memory", async () => {
		const saved = globalThis.indexedDB;
		// @ts-expect-error simulate a browser with storage disabled
		delete globalThis.indexedDB;
		try {
			const backend = createIndexedDbContentBackend();
			await backend.write(record);
			expect(await backend.read()).toEqual(record);
		} finally {
			globalThis.indexedDB = saved;
		}
	});
});
