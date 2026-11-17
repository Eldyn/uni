import { ZodError } from "zod";
import { parseCatalogue } from "$lib/avatar/catalogueSchema";
import { parseRuleCatalogue } from "$lib/shop/rules";

const CONTENT_REFERENCE = /^content:[0-9a-f]{64}$/;

function describeZodError(label: string, error: ZodError): string[] {
	return error.issues.map((issue) => `${label}.${issue.path.join(".")}: ${issue.message}`);
}

function isRecord(value: unknown): value is Record<string, unknown> {
	return typeof value === "object" && value !== null && !Array.isArray(value);
}

function contentReferenceErrors(catalogue: Record<string, unknown>): string[] {
	if (!Array.isArray(catalogue.items)) return [];
	const errors: string[] = [];
	catalogue.items.forEach((item, index) => {
		const asset = isRecord(item) && isRecord(item.asset) ? item.asset : null;
		if (!asset) return;
		const paths = [
			asset.path,
			...(Array.isArray(asset.masks) ? asset.masks : []),
			...(isRecord(asset.faces) ? Object.values(asset.faces) : [])
		];
		for (const path of paths) {
			if (
				typeof path === "string" &&
				path.startsWith("content:") &&
				!CONTENT_REFERENCE.test(path)
			) {
				errors.push(`catalogue.items.${index}.asset: '${path}' is not content:<64 hex>`);
			}
		}
	});
	return errors;
}

/**
 * Check a publish bundle with the same rules the server applies.
 * INFO: mirrors `content::ValidateBundle` (src/content/content_validate.cpp);
 *       the shared fixtures in tests/fixtures/content keep both in step.
 * @returns every problem found; empty when the bundle is valid.
 */
export function validateBundle(bundle: unknown): string[] {
	if (!isRecord(bundle)) return ["bundle must be an object"];
	const errors: string[] = [];
	const version = bundle.content_version;
	if (version !== undefined && (!Number.isInteger(version) || (version as number) < 1)) {
		errors.push("content_version must be a positive integer");
	}
	if (!isRecord(bundle.catalogue)) errors.push("bundle needs an object 'catalogue'");
	if (!isRecord(bundle.rules)) errors.push("bundle needs an object 'rules'");
	if (errors.length > 0 || !isRecord(bundle.catalogue)) return errors;

	errors.push(...contentReferenceErrors(bundle.catalogue));
	try {
		const rules = parseRuleCatalogue(bundle.rules);
		const ruleSetIds = new Set(rules.items.map((rule) => rule.id));
		try {
			parseCatalogue(bundle.catalogue, { ruleSetIds });
		} catch (error) {
			if (!(error instanceof ZodError)) throw error;
			errors.push(...describeZodError("catalogue", error));
		}
	} catch (error) {
		if (!(error instanceof ZodError)) throw error;
		errors.push(...describeZodError("rules", error));
	}
	return errors;
}
