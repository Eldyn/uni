declare module "virtual:avatar-catalogue" {
	const catalogue: unknown;
	export default catalogue;
}

declare module "virtual:rule-catalogue" {
	const catalogue: { official: string[]; items: unknown[] };
	export default catalogue;
}
