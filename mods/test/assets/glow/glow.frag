vec4 modFragment(vec2 uv, vec4 face) {
    float speed = max(uParams[1].x, 0.001);
    float pulse = 0.5 + 0.5 * sin(uTime * speed + uv.x * 6.2831);
    vec3 cool = uParams[0].rgb;
    vec3 hot = vec3(1.0, 0.4, 0.9);
    vec3 tint = mix(cool, hot, pulse);
    return vec4(face.rgb * tint, face.a);
}
