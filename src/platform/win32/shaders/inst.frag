#version 450
layout(push_constant) uniform PC {
    mat4 uMVP;
    mat4 uView;
    vec4 uFogColor;
    vec4 uFogParams;
} pc;

layout(set = 0, binding = 0) uniform sampler2D uTex;

layout(location = 0) in vec2 vUV;
layout(location = 1) in float vLight;
layout(location = 2) in float vDepth;

layout(location = 0) out vec4 fragColor;

void main() {
    vec4 c = texture(uTex, vUV);
    float s = 0.08 + 0.92 * clamp(vLight / 15.0, 0.0, 1.0);
    vec3 col = c.rgb * s;
    if (pc.uFogParams.x > 0.5) {
        float f = clamp((vDepth - pc.uFogParams.y) / max(0.001, pc.uFogParams.z - pc.uFogParams.y), 0.0, 1.0);
        col = mix(col, pc.uFogColor.rgb, f);
    }
    fragColor = vec4(col, 1.0);
}
