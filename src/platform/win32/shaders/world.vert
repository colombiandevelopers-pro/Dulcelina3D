#version 450
layout(push_constant) uniform PC {
    mat4 uMVP;
    mat4 uView;
    vec4 uFogColor;
    vec4 uFogParams; /* x=on, y=start, z=end, w=depthMode */
    vec4 uExtra;     /* x=alphaTest */
} pc;

layout(location = 0) in vec3 aPos;
layout(location = 1) in vec2 aUV;
layout(location = 2) in vec3 aCol;
layout(location = 3) in float aFog;

layout(location = 0) out vec2 vUV;
layout(location = 1) out vec3 vCol;
layout(location = 2) out float vFog;
layout(location = 3) out float vDepth;

void main() {
    vec4 wp = vec4(aPos, 1.0);
    vUV = aUV;
    vCol = aCol;
    vFog = aFog;
    vDepth = -(pc.uView * wp).z;
    gl_Position = pc.uMVP * wp;
    gl_Position.y = -gl_Position.y;
}
