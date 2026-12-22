// Original project example. SPDX-License-Identifier: MIT
#version 120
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
uniform vec2 TextureSize;
uniform vec2 OutputSize;
void main() {
    vec2 pixel=uv*TextureSize;
    vec2 factor=max(floor(OutputSize/InputSize),vec2(1.0));
    vec2 edge=clamp((fract(pixel)-0.5)*factor+0.5,0.0,1.0);
    gl_FragColor=texture2D(Texture,(floor(pixel)+edge)/TextureSize);
}
#endif
