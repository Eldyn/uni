<script lang="ts">
	import * as THREE from "three";
	import { getContext, setContext } from "svelte";
	import { PARENT_KEY, createdObjects, realName, rememberGeometryCreation } from "./realThree";

	let {
		children,
		ref = $bindable(),
		args = [],
		oncreate,
		...rest
	}: {
		children?: import("svelte").Snippet;
		ref?: unknown;
		args?: unknown[];
		oncreate?: (object: unknown) => void;
		[key: string]: unknown;
	} = $props();

	const name = realName();
	const parent = getContext<THREE.Object3D | undefined>(PARENT_KEY);
	const Constructor = (THREE as unknown as Record<string, new (...a: unknown[]) => unknown>)[name];
	const object = new Constructor(...args) as THREE.Object3D & Record<string, unknown>;
	ref = object;
	createdObjects.push(object);
	setContext(PARENT_KEY, object);

	function applyProp(key: string, value: unknown): void {
		if (typeof value === "function" || value === undefined) return;
		const path = key.split(".");
		let holder = object as unknown as Record<string, unknown>;
		for (const step of path.slice(0, -1)) holder = holder[step] as Record<string, unknown>;
		const leaf = path[path.length - 1];
		const current = holder[leaf] as
			| {
					fromArray?: (v: unknown) => void;
					set?: (v: unknown) => void;
					setScalar?: (v: number) => void;
			  }
			| undefined;
		if (Array.isArray(value) && current?.fromArray) current.fromArray(value);
		else if (typeof value === "number" && current?.setScalar) current.setScalar(value);
		else if (typeof current === "object" && current !== null && "isColor" in current)
			current.set?.(value);
		else holder[leaf] = value;
	}

	for (const key of Object.keys(rest)) {
		if (key === "material" && rest[key] === undefined) {
			// Threlte writes an undefined material straight through. Mirror it at
			// creation so a warm-up render can catch a mesh with no material.
			(object as THREE.Mesh).material = undefined as unknown as THREE.Material;
			continue;
		}
		$effect.pre(() => {
			applyProp(key, rest[key]);
		});
	}

	if (parent) {
		const target = parent as unknown as Record<string, unknown>;
		if ((object as unknown as THREE.BufferGeometry).isBufferGeometry) target.geometry = object;
		else if ((object as unknown as THREE.Material).isMaterial) target.material = object;
		else parent.add(object);
	}
	oncreate?.(object);
	if ((object as unknown as THREE.BufferGeometry).isBufferGeometry) {
		rememberGeometryCreation(object as unknown as THREE.BufferGeometry);
	}

	$effect(() => () => {
		parent?.remove(object);
	});
</script>

{#if children}
	{@render children()}
{/if}
