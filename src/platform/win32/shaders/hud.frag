#version 450
layout(set = 0, binding = 0) uniform sampler2D uIdxTex;
layout(set = 0, binding = 1) uniform sampler2D uPalTex;

layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 fragColor;

void main() {
    int idx = int(texture(uIdxTex, vUV).r * 255.0 + 0.5);
    if (idx == 255)
        discard;
    vec3 col = texture(uPalTex, vec2((float(idx) + 0.5) / 256.0, 0.5)).rgb;
    fragColor = vec4(col, 1.0);
}
