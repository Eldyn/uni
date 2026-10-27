// Particle bursts: one instanced quad per live particle. The CPU pool
// (particlePool.ts) owns the simulation and rewrites aPosition/aSize/aColor/
// aProgress every frame; this shader only billboards the shared quad and fades
// it in and out over its own normalized life. No uTime: motion is already
// integrated by the pool, so the shader is a pure function of the attributes.

// highp for world-space positions: a burst can sit far from the board origin
// and mediump loses several units of precision at that range.
precision highp float;

attribute vec3 aPosition;
attribute vec3 aColor;
attribute float aSize;
// Normalized life in [0, 1]; dead slots hold 1 (fully faded out).
attribute float aProgress;

varying vec3 vColor;
varying vec2 vUv;
varying float vAlpha;

const float PARTICLE_FADE_IN_END = 0.12;
const float PARTICLE_FADE_OUT_START = 0.7;

void main() {
	float fadeIn = smoothstep(0.0, PARTICLE_FADE_IN_END, aProgress);
	float fadeOut = 1.0 - smoothstep(PARTICLE_FADE_OUT_START, 1.0, aProgress);
	vAlpha = fadeIn * fadeOut;
	vColor = aColor;
	vUv = position.xy + vec2(0.5);

	// Billboard: camera-right/up read straight off viewMatrix's columns, the
	// same approach as dust.vert.glsl. Every instance shares one orientation
	// facing the camera; only its world offset and size differ.
	vec3 cameraRight = vec3(viewMatrix[0].x, viewMatrix[1].x, viewMatrix[2].x);
	vec3 cameraUp = vec3(viewMatrix[0].y, viewMatrix[1].y, viewMatrix[2].y);

	// The field is mounted at the scene root today, so modelMatrix is the
	// identity — but the pool writes positions into the attributes while the
	// billboard offsets are applied here. Folding the instance position through
	// the model matrix means the shader honours whatever transform the field is
	// mounted under instead of silently ignoring it.
	vec3 worldPosition = (modelMatrix * vec4(aPosition, 1.0)).xyz
		+ cameraRight * position.x * aSize
		+ cameraUp * position.y * aSize;

	gl_Position = projectionMatrix * viewMatrix * vec4(worldPosition, 1.0);
}
