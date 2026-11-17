/**
 * @file loadValidator.mjs
 * @brief Loads the TypeScript bundle validator into plain Node via esbuild.
 *
 * INFO: `$lib` and the rule catalogue virtual module come from the Vite
 *       config, which Node does not run, so both are resolved here. The
 *       rules module only needs the virtual module to exist: the CLI hands
 *       `validateBundle` its own rules.
 */

import { build } from "esbuild";
import { mkdtempSync, rmSync } from "node:fs";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";
import { pathToFileURL } from "node:url";

const FRONTEND_ROOT = resolve(import.meta.dirname, "../..");
const LIB_ROOT = join(FRONTEND_ROOT, "src/lib");
const RULE_CATALOGUE_STUB = "virtual:rule-catalogue";

const resolveViteAliases = {
	name: "resolve-vite-aliases",
	setup(builder) {
		builder.onResolve({ filter: /^\$lib\// }, (args) => ({
			path: resolveWithExtension(join(LIB_ROOT, args.path.slice("$lib/".length)))
		}));
		builder.onResolve({ filter: /^virtual:rule-catalogue$/ }, () => ({
			path: RULE_CATALOGUE_STUB,
			namespace: "stub"
		}));
		builder.onLoad({ filter: /.*/, namespace: "stub" }, () => ({
			contents: "export default { official: [], items: [] };",
			loader: "js"
		}));
	}
};

function resolveWithExtension(path) {
	return path.endsWith(".ts") ? path : `${path}.ts`;
}

/** @returns {Promise<(bundle: unknown) => string[]>} */
export async function loadValidateBundle() {
	const outputDirectory = mkdtempSync(join(tmpdir(), "uni-publish-"));
	const outfile = join(outputDirectory, "validateBundle.mjs");
	try {
		await build({
			entryPoints: [join(LIB_ROOT, "content/validateBundle.ts")],
			bundle: true,
			format: "esm",
			platform: "node",
			outfile,
			plugins: [resolveViteAliases],
			logLevel: "silent"
		});
		const module = await import(pathToFileURL(outfile).href);
		return module.validateBundle;
	} finally {
		rmSync(outputDirectory, { recursive: true, force: true });
	}
}
