vec4 modFragment(vec2 uv, vec4 face) {
    float pulse = 0.5 + 0.5 * sin(uTime * 3.0 + uv.x * 6.2831);
    vec3 tint = mix(vec3(0.2, 0.6, 1.0), vec3(1.0, 0.4, 0.9), pulse);
    return vec4(face.rgb * tint, face.a);
}
