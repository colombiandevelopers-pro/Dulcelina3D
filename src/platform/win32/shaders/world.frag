#version 450
layout(push_constant) uniform PC {
    mat4 uMVP;
    mat4 uView;
    vec4 uFogColor;
    vec4 uFogParams;
    vec4 uExtra;
} pc;

layout(set = 0, binding = 0) uniform sampler2D uTex;

layout(location = 0) in vec2 vUV;
layout(location = 1) in vec3 vCol;
layout(location = 2) in float vFog;
layout(location = 3) in float vDepth;

layout(location = 0) out vec4 fragColor;

void main() {
    vec4 c = texture(uTex, vUV);
    if (pc.uExtra.x > 0.5 && c.a <= 0.01)
        discard;
    vec3 col = c.rgb * vCol;
    if (pc.uFogParams.x > 0.5) {
        float f = (pc.uFogParams.w > 0.5)
            ? clamp((vDepth - pc.uFogParams.y) / max(0.001, pc.uFogParams.z - pc.uFogParams.y), 0.0, 1.0)
            : clamp(vFog, 0.0, 1.0);
        col = mix(col, pc.uFogColor.rgb, f);
    }
    fragColor = vec4(col, pc.uExtra.y > 0.0 ? pc.uExtra.y : 1.0);
}
