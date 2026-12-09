#version 450
// Moonlight XR Native: fullscreen bilinear copy of an offscreen texture (such
// as the half-res room background into a full-res eye target of matching
// format; hardware sRGB decode on sample + encode on write is an identity).
// GPLv3.
layout(set = 0, binding = 0) uniform sampler2D u_tex;
layout(location = 0) in vec2 v_plain;
layout(location = 0) out vec4 fragColor;

void main() {
    fragColor = texture(u_tex, v_plain);
}
