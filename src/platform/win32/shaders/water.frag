#version 450
layout(push_constant) uniform WPC {
    mat4 uMVP;
    mat4 uView;
    vec4 uFogColor;
    vec4 uParams; /* x=time, y=under, z=fogStart, w=fogEnd */
    vec4 uCamPos; /* xyz=cam */
} pc;

layout(set = 0, binding = 0) uniform sampler2D uTex;

layout(location = 0) in vec2 vUV;
layout(location = 1) in vec3 vWorld;
layout(location = 2) in float vDepth;
layout(location = 3) in float vFog;

layout(location = 0) out vec4 fragColor;

void main() {
    float t = pc.uParams.x;
    vec2 uv1 = vUV + vec2(t * 0.015, t * 0.010);
    vec2 uv2 = vUV * 2.0 - vec2(t * 0.011, t * 0.017);
    float w = texture(uTex, uv1).r * 0.65 + texture(uTex, uv2).r * 0.35;
    vec3 V = normalize(pc.uCamPos.xyz - vWorld);
    float fres = pow(1.0 - clamp(abs(V.y), 0.0, 1.0), 3.0);
    float ripple = 0.5 + 0.5 * sin(t * 1.7 + vWorld.x * 0.35 + vWorld.z * 0.27);
    vec3 col = mix(vec3(0.02, 0.12, 0.24), vec3(0.20, 0.62, 0.72),
                   clamp(w * 1.4 + ripple * 0.2, 0.0, 1.0));
    col = mix(col, vec3(0.35, 0.58, 0.88), fres * 0.45);
    vec3 H = normalize(normalize(vec3(0.4, 0.8, 0.4)) + V);
    float spec = pow(max(H.y, 0.0), 48.0);
    float glint = smoothstep(0.55, 1.0, w) * (0.4 + 0.6 * ripple);
    col += vec3(1.0, 0.98, 0.9) * spec * glint * 0.9;
    float under = pc.uParams.y;
    if (under > 0.5)
        col = mix(col, vec3(0.02, 0.12, 0.20), 0.55);
    float f = (under > 0.5)
        ? clamp((vDepth - pc.uParams.z) / max(0.001, pc.uParams.w - pc.uParams.z), 0.0, 1.0)
        : clamp(vFog, 0.0, 1.0);
    col = mix(col, pc.uFogColor.rgb, f);
    fragColor = vec4(col, under > 0.5 ? 0.92 : 0.78);
}
