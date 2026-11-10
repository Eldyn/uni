#!/usr/bin/env node
/**
 * @file publish.mjs
 * @brief Publishes the avatar catalogue and rule sets as live content.
 *
 * Usage: npm run content:publish -- --url <server> [--activate | --rollback | --dry-run]
 * The bearer token comes from the UNI_PUBLISH_TOKEN environment variable.
 */

import { readFileSync } from "node:fs";
import { join, resolve } from "node:path";
import { loadValidateBundle } from "./lib/loadValidator.mjs";
import { parseArguments, runPublish, runRollback } from "./lib/publishClient.mjs";
import { buildBundle } from "./lib/publishBundle.mjs";

const FRONTEND_ROOT = resolve(import.meta.dirname, "..");

async function main() {
	const options = parseArguments(process.argv.slice(2), process.env);
	const clientOptions = {
		...options,
		fetchImpl: fetch,
		readFile: readFileSync,
		log: console.log,
		logError: console.error
	};
	if (options.rollback) return runRollback(clientOptions);

	const { bundle, assets, builtIn } = buildBundle({
		catalogueDirectory: join(FRONTEND_ROOT, "../avatar/catalogue"),
		publicDirectory: join(FRONTEND_ROOT, "public/assets")
	});
	const problems = (await loadValidateBundle())(bundle);
	if (problems.length > 0) {
		console.error(`Bundle is invalid (${problems.length}):`);
		for (const problem of problems) console.error(`  ${problem}`);
		return 1;
	}
	for (const path of builtIn)
		console.log(`Not hashed (folder or non-PNG), stays built-in: ${path}`);
	return runPublish({ ...clientOptions, bundle, assets });
}

main().then(
	(exitCode) => {
		process.exitCode = exitCode;
	},
	(error) => {
		console.error(error.message);
		process.exitCode = 1;
	}
);
