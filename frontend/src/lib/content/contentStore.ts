import { openDB, type DBSchema, type IDBPDatabase } from "idb";

/** The last live content the server sent, kept for the next launch. */
export interface StoredContent {
	contentVersion: number;
	/** The `ETag` the server sent, so the next check can revalidate. */
	etag: string | null;
	catalogue: unknown;
	rules: unknown;
}

export interface ContentBackend {
	read(): Promise<StoredContent | undefined>;
	write(record: StoredContent): Promise<void>;
	clear(): Promise<void>;
}

const DB_NAME = "uni-live-content";
const STORE_NAME = "content";
const RECORD_KEY = "live";

interface ContentDatabase extends DBSchema {
	content: { key: string; value: StoredContent };
}

/** In-memory backend: the test double, and the fallback when storage is off. */
export function createMemoryContentBackend(): ContentBackend {
	let stored: StoredContent | undefined;
	return {
		read: async () => stored && structuredClone(stored),
		write: async (record) => {
			stored = structuredClone(record);
		},
		clear: async () => {
			stored = undefined;
		}
	};
}

/**
 * IndexedDB backend with one record. INFO: without `indexedDB` it returns the
 * in-memory backend, so live content then lasts for the session only.
 */
export function createIndexedDbContentBackend(): ContentBackend {
	if (typeof indexedDB === "undefined") return createMemoryContentBackend();

	let dbPromise: Promise<IDBPDatabase<ContentDatabase>> | null = null;
	const openDb = () => {
		dbPromise ??= openDB<ContentDatabase>(DB_NAME, 1, {
			upgrade(db) {
				db.createObjectStore(STORE_NAME);
			}
		});
		return dbPromise;
	};
	return {
		read: async () => (await openDb()).get(STORE_NAME, RECORD_KEY),
		write: async (record) => {
			await (await openDb()).put(STORE_NAME, record, RECORD_KEY);
		},
		clear: async () => {
			await (await openDb()).delete(STORE_NAME, RECORD_KEY);
		}
	};
}
