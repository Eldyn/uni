/**
 * @file publishClient.mjs
 * @brief Talks to the server's `/content/admin/*` publish routes.
 *
 * INFO: routes and status codes follow src/controllers/content_controller.cpp.
 */

const FLAGS_WITH_VALUE = new Set(["--url"]);
const BOOLEAN_FLAGS = new Map([
	["--activate", "activate"],
	["--rollback", "rollback"],
	["--dry-run", "dryRun"]
]);

export const RESTART_REMINDER =
	"Activation takes effect on the next server restart; running servers keep serving the old content.";

/** @returns {{ url?: string, token?: string, activate: boolean, rollback: boolean, dryRun: boolean }} */
export function parseArguments(argv, env) {
	const parsed = { token: env.UNI_PUBLISH_TOKEN, activate: false, rollback: false, dryRun: false };
	for (let index = 0; index < argv.length; index += 1) {
		const flag = argv[index];
		if (FLAGS_WITH_VALUE.has(flag)) {
			const value = argv[index + 1];
			if (value === undefined || value.startsWith("--")) throw new Error(`${flag} needs a value`);
			parsed.url = value;
			index += 1;
		} else if (BOOLEAN_FLAGS.has(flag)) {
			parsed[BOOLEAN_FLAGS.get(flag)] = true;
		} else {
			throw new Error(`unknown argument ${flag}`);
		}
	}
	return parsed;
}

function adminHeaders(token, extra = {}) {
	return { Authorization: `Bearer ${token}`, ...extra };
}

async function readJson(response) {
	try {
		return await response.json();
	} catch {
		return {};
	}
}

/** @returns {Promise<string>} a one-line reason for a refused request. */
async function describeFailure(response) {
	if (response.status === 401)
		return "401: the publish token was refused (check UNI_PUBLISH_TOKEN)";
	if (response.status === 404) {
		return "404: the publish routes are off; the server needs UNI_PUBLISH_TOKEN set";
	}
	const body = await readJson(response);
	const detail = Array.isArray(body.errors) ? body.errors.join("; ") : "";
	return `${response.status}${detail ? `: ${detail}` : ""}`;
}

function missingInput({ url, token }) {
	if (!url) return "--url is required";
	if (!token) return "set UNI_PUBLISH_TOKEN";
	return null;
}

async function assetExists(options, sha256) {
	const response = await options.fetchImpl(`${options.url}/content/a/${sha256}.png`, {
		method: "HEAD"
	});
	return response.status === 200;
}

async function uploadMissingAssets(options) {
	let uploaded = 0;
	for (const [sha256, file] of options.assets) {
		if (await assetExists(options, sha256)) continue;
		const response = await options.fetchImpl(`${options.url}/content/admin/a/${sha256}`, {
			method: "PUT",
			headers: adminHeaders(options.token, { "Content-Type": "image/png" }),
			body: options.readFile(file)
		});
		if (response.status !== 200 && response.status !== 201) {
			options.logError(`asset ${file} refused: ${await describeFailure(response)}`);
			return null;
		}
		uploaded += 1;
	}
	return uploaded;
}

async function postJson(options, path, body) {
	return options.fetchImpl(`${options.url}${path}`, {
		method: "POST",
		headers: adminHeaders(options.token, { "Content-Type": "application/json" }),
		body: JSON.stringify(body)
	});
}

/** Upload the missing assets, stage the bundle, optionally activate it. @returns exit code. */
export async function runPublish(options) {
	if (options.dryRun) {
		options.log(`Dry run: bundle is valid, ${options.assets.size} asset(s); nothing sent.`);
		return 0;
	}
	const problem = missingInput(options);
	if (problem) {
		options.logError(problem);
		return 1;
	}

	const uploaded = await uploadMissingAssets(options);
	if (uploaded === null) return 1;
	options.log(
		`Assets: ${uploaded} uploaded, ${options.assets.size - uploaded} already on the server.`
	);

	const staged = await postJson(options, "/content/admin/versions", options.bundle);
	if (staged.status !== 201) {
		options.logError(`bundle refused, ${await describeFailure(staged)}`);
		return 1;
	}
	const { version } = await readJson(staged);
	options.log(`Staged version ${version}.`);

	if (!options.activate) {
		options.log(`Run again with --activate to switch to it. ${RESTART_REMINDER}`);
		return 0;
	}
	const activated = await postJson(options, "/content/admin/activate", { version });
	if (activated.status !== 200) {
		options.logError(`activate refused, ${await describeFailure(activated)}`);
		return 1;
	}
	options.log(`Activated version ${version}. ${RESTART_REMINDER}`);
	return 0;
}

/** Point `active` back at the previous version. @returns exit code. */
export async function runRollback(options) {
	const problem = missingInput(options);
	if (problem) {
		options.logError(problem);
		return 1;
	}
	const response = await postJson(options, "/content/admin/rollback", {});
	if (response.status !== 200) {
		options.logError(`rollback refused, ${await describeFailure(response)}`);
		return 1;
	}
	const { active } = await readJson(response);
	options.log(`Rolled back to version ${active}. ${RESTART_REMINDER}`);
	return 0;
}
