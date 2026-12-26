#version 460
layout (location = 0) in vec3 inPos;
layout (location = 1) in vec2 inUV;
layout (location = 2) in vec4 inClr;

layout (location = 0) out vec2 outUV;
layout (location = 1) out vec4 outClr;

void main()
{
    gl_Position = vec4(inPos, 1.0);
    outUV = inUV;
    outClr = inClr;
}
