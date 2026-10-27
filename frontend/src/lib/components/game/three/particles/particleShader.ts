/**
 * @file particleShader.ts
 * @brief Assembles the particle burst vertex/fragment sources. Kept as pure
 * functions rather than inline in ParticleField.svelte for the same reason as
 * dust/dustShader.ts: a unit test can read exactly the GLSL handed to
 * THREE.ShaderMaterial, which the component's Threlte mock never sees.
 *
 * Neither source gets a precision prefix here — three.js prepends its own
 * default, and each shader declares the precision it needs itself.
 */

import particleVertexSource from "$lib/shaders/particle.vert.glsl?raw";
import particleFragmentSource from "$lib/shaders/particle.frag.glsl?raw";

export function buildParticleVertexShader(): string {
	return particleVertexSource;
}

export function buildParticleFragmentShader(): string {
	return particleFragmentSource;
}
