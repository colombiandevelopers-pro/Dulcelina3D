#version 450
layout(push_constant) uniform PC {
    mat4 uMVP;
    mat4 uView;
    vec4 uFogColor;
    vec4 uFogParams; /* x=on, y=start, z=end, w=unused */
} pc;

layout(location = 0) in vec3 aPos;
layout(location = 1) in vec2 aUV;
layout(location = 2) in float aLight;
layout(location = 3) in vec4 aInst0;
layout(location = 4) in vec4 aInst1;
layout(location = 5) in vec4 aInst2;
layout(location = 6) in vec4 aInst3;

layout(location = 0) out vec2 vUV;
layout(location = 1) out float vLight;
layout(location = 2) out float vDepth;

void main() {
    mat4 inst = mat4(aInst0, aInst1, aInst2, aInst3);
    vec4 wp = inst * vec4(aPos, 1.0);
    vUV = aUV;
    vLight = aLight;
    vDepth = -(pc.uView * wp).z;
    gl_Position = pc.uMVP * wp;
    gl_Position.y = -gl_Position.y;
}
