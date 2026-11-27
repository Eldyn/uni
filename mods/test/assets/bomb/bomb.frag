// INFO: a fake 2.5D sphere. The quad becomes a lit disc, the face sprite is
//       wrapped on its normal and rolled by distance moved (uTravel), and a
//       barrel lens bends the edge like a fisheye.
//       uParams[0] = (lens strength, roll per world unit, stretch per speed,
//                     disc radius in quad units)
//       uParams[1] = (body rgb, unused)  uParams[2] = (rim rgb, rim power)
//       uParams[3] = (fuse glow rgb, glow strength)

const float HALF_PI = 1.5707963;

vec3 rotateX(vec3 v, float a) {
    float c = cos(a);
    float s = sin(a);
    return vec3(v.x, c * v.y - s * v.z, s * v.y + c * v.z);
}

vec3 rotateY(vec3 v, float a) {
    float c = cos(a);
    float s = sin(a);
    return vec3(c * v.x + s * v.z, v.y, -s * v.x + c * v.z);
}

vec4 modFragment(vec2 uv, vec4 unusedFace) {
    float lens = uParams[0].x;
    float roll = uParams[0].y;
    float stretchPerSpeed = uParams[0].z;
    float radius = clamp(uParams[0].w, 0.3, 1.0);

    vec2 p = (uv * 2.0 - 1.0) / radius;

    // INFO: squash along the screen-space travel direction at speed.
    vec2 heading = vec2(uVelocity.x, -uVelocity.z);
    float headingLength = length(heading);
    if (headingLength > 0.0001) {
        vec2 dir = heading / headingLength;
        float stretch = clamp(uSpeed * stretchPerSpeed, 0.0, 0.3);
        float along = dot(p, dir);
        p += dir * along * (1.0 / (1.0 + stretch) - 1.0);
        p -= vec2(-dir.y, dir.x) * dot(p, vec2(-dir.y, dir.x)) * stretch * 0.5;
    }

    float r2 = dot(p, p);
    if (r2 > 1.0) return vec4(0.0);

    // INFO: barrel lens; the rim samples farther out than a flat disc.
    vec2 bent = p * (1.0 + lens * r2) / (1.0 + lens);
    float bentR2 = min(dot(bent, bent), 1.0);
    vec3 normal = vec3(bent, sqrt(1.0 - bentR2));

    // INFO: roll the surface under the view by distance travelled.
    vec3 surface = rotateY(normal, -uTravel.x * roll);
    surface = rotateX(surface, -uTravel.z * roll);
    float backSide = step(surface.z, 0.0);
    vec2 wrapped = asin(clamp(surface.xy, -1.0, 1.0)) / HALF_PI;
    wrapped.x = mix(wrapped.x, -wrapped.x, backSide);
    vec2 faceUv = wrapped * 0.5 + 0.5;
    vec4 art = texture2D(uFace, uFaceRect.xy + faceUv * uFaceRect.zw);

    vec3 body = uParams[1].rgb;
    vec3 albedo = mix(body, art.rgb, art.a);

    vec3 key = normalize(vec3(-0.45, 0.6, 0.75));
    float diffuse = max(dot(normal, key), 0.0);
    float ambient = 0.35;
    vec3 halfway = normalize(key + vec3(0.0, 0.0, 1.0));
    float specular = pow(max(dot(normal, halfway), 0.0), 36.0) * 0.6;
    float rimPower = max(uParams[2].w, 1.0);
    float rim = pow(1.0 - normal.z, rimPower);

    vec3 lit = albedo * (ambient + diffuse * 0.85) + vec3(specular);
    lit += uParams[2].rgb * rim;

    // INFO: the fuse glow flickers near the top of the disc.
    float flicker = 0.75 + 0.25 * sin(uTime * 31.0) * sin(uTime * 17.0);
    float top = smoothstep(0.2, 1.0, p.y) * smoothstep(1.0, 0.6, abs(p.x) + 0.4);
    lit += uParams[3].rgb * uParams[3].w * top * flicker;

    return vec4(lit, 1.0);
}
