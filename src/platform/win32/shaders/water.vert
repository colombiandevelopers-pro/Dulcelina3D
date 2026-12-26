#version 450
layout(push_constant) uniform WPC {
    mat4 uMVP;
    mat4 uView;
    vec4 uFogColor;
    vec4 uParams; /* x=time, y=under, z=fogStart, w=fogEnd */
    vec4 uCamPos; /* xyz=cam */
} pc;

layout(location = 0) in vec3 aPos;
layout(location = 1) in vec2 aUV;
layout(location = 2) in vec3 aCol;
layout(location = 3) in float aFog;

layout(location = 0) out vec2 vUV;
layout(location = 1) out vec3 vWorld;
layout(location = 2) out float vDepth;
layout(location = 3) out float vFog;

void main() {
    vec3 wp = aPos;
    wp.y += sin(wp.x * 0.9 + pc.uParams.x * 1.6) * 0.06
          + cos(wp.z * 1.1 + pc.uParams.x * 1.3) * 0.06;
    vUV = aUV;
    vWorld = wp;
    vFog = aFog;
    vec4 wv = vec4(wp, 1.0);
    vDepth = -(pc.uView * wv).z;
    gl_Position = pc.uMVP * wv;
    gl_Position.y = -gl_Position.y;
}
