#version 460
layout (location = 0) in vec2 inUV;
layout (location = 1) in vec4 inClr;
layout (location = 0) out vec4 outColor;

layout (binding = 0) uniform sampler2D uTex;

void main()
{
    vec4 t = texture(uTex, inUV);
    float a = abs(inClr.a);
    if (inClr.a < 0.0 && t.a < 0.5)
        discard;
    outColor = vec4(t.rgb * inClr.rgb, t.a * a);
}
