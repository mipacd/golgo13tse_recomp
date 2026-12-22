// Original project example: mild horizontal chroma bleed, not a full NTSC encoder.
// SPDX-License-Identifier: MIT
#version 120
#pragma parameter BLEED "Chroma bleed" 0.50 0.0 1.0 0.05
varying vec2 uv;
#ifdef VERTEX
attribute vec2 VertexCoord;
attribute vec2 TexCoord;
uniform mat4 MVPMatrix;
void main() { gl_Position=MVPMatrix*vec4(VertexCoord,0.0,1.0); uv=TexCoord; }
#endif
#ifdef FRAGMENT
uniform sampler2D Texture;
uniform vec2 TextureSize;
uniform float BLEED;
void main() {
    vec3 center=texture2D(Texture,uv).rgb;
    vec3 blurred=(texture2D(Texture,uv-vec2(1.0/TextureSize.x,0.0)).rgb+2.0*center+texture2D(Texture,uv+vec2(1.0/TextureSize.x,0.0)).rgb)*0.25;
    vec3 weights=vec3(0.299,0.587,0.114);
    float luma=dot(center,weights);
    vec3 chroma=blurred-vec3(dot(blurred,weights));
    gl_FragColor=vec4(mix(center,vec3(luma)+chroma,BLEED),1.0);
}
#endif
