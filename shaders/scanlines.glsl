// Original project example. SPDX-License-Identifier: MIT
#version 120
#pragma parameter STRENGTH "Scanline strength" 0.30 0.0 0.9 0.05
varying vec2 uv;
#ifdef VERTEX
attribute vec2 VertexCoord;
attribute vec2 TexCoord;
uniform mat4 MVPMatrix;
void main() { gl_Position=MVPMatrix*vec4(VertexCoord,0.0,1.0); uv=TexCoord; }
#endif
#ifdef FRAGMENT
uniform sampler2D Texture;
uniform vec2 InputSize;
uniform float STRENGTH;
void main() {
    vec4 color=texture2D(Texture,uv);
    float beam=0.5+0.5*cos(6.28318530718*uv.y*InputSize.y);
    gl_FragColor=vec4(color.rgb*(1.0-STRENGTH*beam),color.a);
}
#endif
