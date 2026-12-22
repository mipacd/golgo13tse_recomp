#include "shader_pipeline.hpp"
#include <SDL.h>
#include <SDL_opengl.h>
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <map>
#include <stdexcept>

namespace golgo::host {
namespace {
struct GL {
#define GL_PROC(result,name,args) using name##Fn=result (APIENTRY*) args; name##Fn name=nullptr;
    GL_PROC(void,GetIntegerv,(GLenum,GLint*)) GL_PROC(GLboolean,IsEnabled,(GLenum))
    GL_PROC(void,Enable,(GLenum)) GL_PROC(void,Disable,(GLenum)) GL_PROC(void,Viewport,(GLint,GLint,GLsizei,GLsizei))
    GL_PROC(void,ActiveTexture,(GLenum)) GL_PROC(void,GenTextures,(GLsizei,GLuint*)) GL_PROC(void,DeleteTextures,(GLsizei,const GLuint*))
    GL_PROC(void,BindTexture,(GLenum,GLuint)) GL_PROC(void,TexParameteri,(GLenum,GLenum,GLint))
    GL_PROC(void,GetTexParameteriv,(GLenum,GLenum,GLint*))
    GL_PROC(void,TexImage2D,(GLenum,GLint,GLint,GLsizei,GLsizei,GLint,GLenum,GLenum,const void*))
    GL_PROC(void,GenerateMipmap,(GLenum)) GL_PROC(void,CopyTexSubImage2D,(GLenum,GLint,GLint,GLint,GLint,GLint,GLsizei,GLsizei))
    GL_PROC(void,GenFramebuffers,(GLsizei,GLuint*)) GL_PROC(void,DeleteFramebuffers,(GLsizei,const GLuint*))
    GL_PROC(void,BindFramebuffer,(GLenum,GLuint)) GL_PROC(void,FramebufferTexture2D,(GLenum,GLenum,GLenum,GLuint,GLint))
    GL_PROC(GLenum,CheckFramebufferStatus,(GLenum))
    GL_PROC(GLuint,CreateShader,(GLenum)) GL_PROC(void,ShaderSource,(GLuint,GLsizei,const GLchar* const*,const GLint*))
    GL_PROC(void,CompileShader,(GLuint)) GL_PROC(void,GetShaderiv,(GLuint,GLenum,GLint*)) GL_PROC(void,GetShaderInfoLog,(GLuint,GLsizei,GLsizei*,GLchar*)) GL_PROC(void,DeleteShader,(GLuint))
    GL_PROC(GLuint,CreateProgram,(void)) GL_PROC(void,AttachShader,(GLuint,GLuint)) GL_PROC(void,LinkProgram,(GLuint))
    GL_PROC(void,GetProgramiv,(GLuint,GLenum,GLint*)) GL_PROC(void,GetProgramInfoLog,(GLuint,GLsizei,GLsizei*,GLchar*))
    GL_PROC(void,DeleteProgram,(GLuint)) GL_PROC(void,UseProgram,(GLuint)) GL_PROC(GLint,GetUniformLocation,(GLuint,const GLchar*))
    GL_PROC(void,Uniform1i,(GLint,GLint)) GL_PROC(void,Uniform1f,(GLint,GLfloat)) GL_PROC(void,Uniform2f,(GLint,GLfloat,GLfloat))
    GL_PROC(void,UniformMatrix4fv,(GLint,GLsizei,GLboolean,const GLfloat*))
    GL_PROC(void,GenBuffers,(GLsizei,GLuint*)) GL_PROC(void,DeleteBuffers,(GLsizei,const GLuint*)) GL_PROC(void,BindBuffer,(GLenum,GLuint))
    GL_PROC(void,BufferData,(GLenum,GLsizeiptr,const void*,GLenum))
    GL_PROC(void,GenVertexArrays,(GLsizei,GLuint*)) GL_PROC(void,DeleteVertexArrays,(GLsizei,const GLuint*)) GL_PROC(void,BindVertexArray,(GLuint))
    GL_PROC(GLint,GetAttribLocation,(GLuint,const GLchar*)) GL_PROC(void,EnableVertexAttribArray,(GLuint))
    GL_PROC(void,DisableVertexAttribArray,(GLuint))
    GL_PROC(void,VertexAttribPointer,(GLuint,GLint,GLenum,GLboolean,GLsizei,const void*)) GL_PROC(void,DrawArrays,(GLenum,GLint,GLsizei))
#undef GL_PROC
    bool load() {
#define GOLGO_GL_LOAD(name) name=reinterpret_cast<name##Fn>(SDL_GL_GetProcAddress("gl" #name)); if (!name) name=reinterpret_cast<name##Fn>(SDL_GL_GetProcAddress("gl" #name "EXT")); if (!name) name=reinterpret_cast<name##Fn>(SDL_GL_GetProcAddress("gl" #name "APPLE")); if (!name) return false;
        GOLGO_GL_LOAD(GetIntegerv) GOLGO_GL_LOAD(IsEnabled) GOLGO_GL_LOAD(Enable) GOLGO_GL_LOAD(Disable) GOLGO_GL_LOAD(Viewport)
        GOLGO_GL_LOAD(ActiveTexture) GOLGO_GL_LOAD(GenTextures) GOLGO_GL_LOAD(DeleteTextures) GOLGO_GL_LOAD(BindTexture) GOLGO_GL_LOAD(TexParameteri) GOLGO_GL_LOAD(GetTexParameteriv) GOLGO_GL_LOAD(TexImage2D) GOLGO_GL_LOAD(GenerateMipmap) GOLGO_GL_LOAD(CopyTexSubImage2D)
        GOLGO_GL_LOAD(GenFramebuffers) GOLGO_GL_LOAD(DeleteFramebuffers) GOLGO_GL_LOAD(BindFramebuffer) GOLGO_GL_LOAD(FramebufferTexture2D) GOLGO_GL_LOAD(CheckFramebufferStatus)
        GOLGO_GL_LOAD(CreateShader) GOLGO_GL_LOAD(ShaderSource) GOLGO_GL_LOAD(CompileShader) GOLGO_GL_LOAD(GetShaderiv) GOLGO_GL_LOAD(GetShaderInfoLog) GOLGO_GL_LOAD(DeleteShader)
        GOLGO_GL_LOAD(CreateProgram) GOLGO_GL_LOAD(AttachShader) GOLGO_GL_LOAD(LinkProgram) GOLGO_GL_LOAD(GetProgramiv) GOLGO_GL_LOAD(GetProgramInfoLog) GOLGO_GL_LOAD(DeleteProgram) GOLGO_GL_LOAD(UseProgram)
        GOLGO_GL_LOAD(GetUniformLocation) GOLGO_GL_LOAD(Uniform1i) GOLGO_GL_LOAD(Uniform1f) GOLGO_GL_LOAD(Uniform2f) GOLGO_GL_LOAD(UniformMatrix4fv)
        GOLGO_GL_LOAD(GenBuffers) GOLGO_GL_LOAD(DeleteBuffers) GOLGO_GL_LOAD(BindBuffer) GOLGO_GL_LOAD(BufferData) GOLGO_GL_LOAD(GenVertexArrays) GOLGO_GL_LOAD(DeleteVertexArrays) GOLGO_GL_LOAD(BindVertexArray)
        GOLGO_GL_LOAD(GetAttribLocation) GOLGO_GL_LOAD(EnableVertexAttribArray) GOLGO_GL_LOAD(DisableVertexAttribArray) GOLGO_GL_LOAD(VertexAttribPointer) GOLGO_GL_LOAD(DrawArrays)
#undef GOLGO_GL_LOAD
        return true;
    }
};
struct State {
    GL& gl; GLint program,fbo,vao,buffer,active,viewport[4]; std::vector<GLint> textures; std::vector<GLboolean> texture_enabled;
    std::array<GLboolean,6> enabled{};
    static constexpr GLenum flags[]={GL_BLEND,GL_SCISSOR_TEST,GL_DEPTH_TEST,GL_CULL_FACE,GL_STENCIL_TEST,GL_FRAMEBUFFER_SRGB};
    explicit State(GL& api):gl(api) {
        gl.GetIntegerv(GL_CURRENT_PROGRAM,&program); gl.GetIntegerv(GL_FRAMEBUFFER_BINDING,&fbo); gl.GetIntegerv(GL_VERTEX_ARRAY_BINDING,&vao);
        gl.GetIntegerv(GL_ARRAY_BUFFER_BINDING,&buffer); gl.GetIntegerv(GL_ACTIVE_TEXTURE,&active); gl.GetIntegerv(GL_VIEWPORT,viewport);
        GLint units=0; gl.GetIntegerv(GL_MAX_TEXTURE_IMAGE_UNITS,&units); textures.resize(std::min(units,32)); texture_enabled.resize(textures.size());
        for (unsigned i=0;i<textures.size();++i) { gl.ActiveTexture(GL_TEXTURE0+i); gl.GetIntegerv(GL_TEXTURE_BINDING_2D,&textures[i]); texture_enabled[i]=gl.IsEnabled(GL_TEXTURE_2D); }
        for (unsigned i=0;i<enabled.size();++i) { enabled[i]=gl.IsEnabled(flags[i]); gl.Disable(flags[i]); }
    }
    ~State() {
        for (unsigned i=0;i<textures.size();++i) { gl.ActiveTexture(GL_TEXTURE0+i); gl.BindTexture(GL_TEXTURE_2D,textures[i]); if (texture_enabled[i]) gl.Enable(GL_TEXTURE_2D); else gl.Disable(GL_TEXTURE_2D); }
        gl.ActiveTexture(active); gl.UseProgram(program); gl.BindFramebuffer(GL_FRAMEBUFFER,fbo); gl.BindVertexArray(vao); gl.BindBuffer(GL_ARRAY_BUFFER,buffer);
        gl.Viewport(viewport[0],viewport[1],viewport[2],viewport[3]);
        for (unsigned i=0;i<enabled.size();++i) if (enabled[i]) gl.Enable(flags[i]); else gl.Disable(flags[i]);
    }
};
struct TextureParameters {
    GL& gl; GLuint texture; GLint values[4]{};
    static constexpr GLenum names[]={GL_TEXTURE_MIN_FILTER,GL_TEXTURE_MAG_FILTER,GL_TEXTURE_WRAP_S,GL_TEXTURE_WRAP_T};
    TextureParameters(GL& api,GLuint id):gl(api),texture(id) { for (unsigned i=0;i<4;++i) gl.GetTexParameteriv(GL_TEXTURE_2D,names[i],values+i); }
    ~TextureParameters() { gl.BindTexture(GL_TEXTURE_2D,texture); for (unsigned i=0;i<4;++i) gl.TexParameteri(GL_TEXTURE_2D,names[i],values[i]); }
};
ShaderDestination viewport_destination(SDL_Renderer* renderer,const State& state,ShaderDestination destination){
    if(!std::isfinite(destination.x) || !std::isfinite(destination.y) || !std::isfinite(destination.width) || !std::isfinite(destination.height) ||
       destination.x<0 || destination.y<0 || destination.width<=0 || destination.height<=0)
        throw std::runtime_error("INVALID SHADER DESTINATION");
    if(destination.coordinates==ShaderCoordinates::LogicalSDL){
        float sx=1,sy=1;SDL_RenderGetScale(renderer,&sx,&sy);
        if(state.viewport[2]<=0 || state.viewport[3]<=0 || sx<=0 || sy<=0)throw std::runtime_error("INVALID SDL SHADER SCALE");
        destination.x*=sx/state.viewport[2];destination.width*=sx/state.viewport[2];
        destination.y*=sy/state.viewport[3];destination.height*=sy/state.viewport[3];
    }
    if(destination.x>=1 || destination.y>=1 || destination.width>2 || destination.height>2)
        throw std::runtime_error("SHADER DESTINATION OUTSIDE VIEWPORT");
    return destination;
}
GLint wrap_mode(const std::string& mode) {
    if (mode=="clamp_to_edge") return GL_CLAMP_TO_EDGE;
    if (mode=="clamp_to_border") return GL_CLAMP_TO_BORDER;
    if (mode=="repeat") return GL_REPEAT;
    if (mode=="mirrored_repeat") return GL_MIRRORED_REPEAT;
    throw std::runtime_error("UNSUPPORTED SHADER WRAP MODE");
}
int scaled(ShaderScale setting,int source,int viewport) {
    const auto base=setting.kind==ShaderScaleKind::Source ? source : setting.kind==ShaderScaleKind::Viewport ? viewport : 1;
    const auto value=std::round(base*setting.value);
    if (value<1 || value>8192) throw std::runtime_error("SHADER TARGET MUST BE BETWEEN 1 AND 8192 PIXELS"); return static_cast<int>(value);
}
std::string stage_source(std::string text,const char* stage) {
    std::string version="#version 120\n";
    const auto at=text.find("#version");
    if (at!=std::string::npos) { const auto end=text.find('\n',at); version=text.substr(at,end-at)+'\n'; text.erase(at,end==std::string::npos ? text.size()-at : end-at+1); }
    return version+"#define "+stage+"\n#define PARAMETER_UNIFORM\n#line 1\n"+text;
}
}
struct ShaderPipeline::Impl {
    struct Pass { ShaderPass info; GLuint program=0,texture=0,fbo=0; int width=0,height=0; };
    struct Lookup { ShaderLookup info; GLuint texture=0; };
    struct History { GLuint texture=0; int width=0,height=0; };
    SDL_Renderer* renderer=nullptr; GL gl; bool available=false;
    GLuint vao=0,vbo=0,copy_fbo=0,copy_program=0; std::vector<Pass> chain; std::vector<Lookup> lookups;
    std::array<History,8> history{}; unsigned history_count=0; std::uint64_t last_frame=~std::uint64_t(0);
    void texture_settings(bool linear,bool mipmap,const std::string& wrap) {
        gl.TexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,mipmap ? (linear ? GL_LINEAR_MIPMAP_LINEAR : GL_NEAREST_MIPMAP_NEAREST) : linear ? GL_LINEAR : GL_NEAREST);
        gl.TexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,linear ? GL_LINEAR : GL_NEAREST);
        const auto mode=wrap_mode(wrap); gl.TexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,mode); gl.TexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,mode);
        if (mipmap) gl.GenerateMipmap(GL_TEXTURE_2D);
    }
    void discard(std::vector<Pass>& passes,std::vector<Lookup>& images) {
        for (auto& pass:passes) { if (pass.program) gl.DeleteProgram(pass.program); if (pass.texture) gl.DeleteTextures(1,&pass.texture); if (pass.fbo) gl.DeleteFramebuffers(1,&pass.fbo); }
        for (auto& image:images) if (image.texture) gl.DeleteTextures(1,&image.texture);
        passes.clear(); images.clear();
    }
    void reset_history() {
        for (auto& item:history) { if (item.texture) gl.DeleteTextures(1,&item.texture); item={}; }
        history_count=0; last_frame=~std::uint64_t(0);
    }
    void target(Pass& pass,int width,int height) {
        if (!pass.texture) gl.GenTextures(1,&pass.texture);
        gl.BindTexture(GL_TEXTURE_2D,pass.texture);
        const auto format=pass.info.framebuffer==ShaderFramebuffer::Float16 ? GL_RGBA16F : pass.info.framebuffer==ShaderFramebuffer::SRGB8 ? GL_SRGB8_ALPHA8 : GL_RGBA8;
        if (pass.width!=width || pass.height!=height) gl.TexImage2D(GL_TEXTURE_2D,0,format,width,height,0,GL_RGBA,GL_UNSIGNED_BYTE,nullptr);
        pass.width=width; pass.height=height;
        if (!pass.fbo) gl.GenFramebuffers(1,&pass.fbo);
        gl.BindFramebuffer(GL_FRAMEBUFFER,pass.fbo); gl.FramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,pass.texture,0);
        if (gl.CheckFramebufferStatus(GL_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE) throw std::runtime_error("GPU DOES NOT SUPPORT SHADER TARGET FORMAT/SIZE");
    }
    GLuint compile(const std::string& source,GLenum stage) {
        const auto object=gl.CreateShader(stage); const auto code=stage_source(source,stage==GL_VERTEX_SHADER ? "VERTEX" : "FRAGMENT");
        const char* pointer=code.c_str(); gl.ShaderSource(object,1,&pointer,nullptr); gl.CompileShader(object);
        GLint okay=0; gl.GetShaderiv(object,GL_COMPILE_STATUS,&okay);
        if (!okay) { char log[2048]{}; gl.GetShaderInfoLog(object,sizeof(log),nullptr,log); gl.DeleteShader(object); throw std::runtime_error(log); } return object;
    }
    GLuint program(const ShaderPass& pass) {
        GLuint vertex=0,fragment=0,result=0;
        try {
            vertex=compile(pass.source,GL_VERTEX_SHADER); fragment=compile(pass.source,GL_FRAGMENT_SHADER);
            result=gl.CreateProgram(); gl.AttachShader(result,vertex); gl.AttachShader(result,fragment); gl.LinkProgram(result);
            GLint okay=0; gl.GetProgramiv(result,GL_LINK_STATUS,&okay);
            if (!okay) { char log[2048]{}; gl.GetProgramInfoLog(result,sizeof(log),nullptr,log); throw std::runtime_error(log); }
            if (gl.GetAttribLocation(result,"VertexCoord")<0) throw std::runtime_error("USE A MODERN RETROARCH GLSL VERTEXCOORD SHADER");
            if (gl.GetUniformLocation(result,"FeedbackTexture")>=0) throw std::runtime_error("FEEDBACK FRAMEBUFFERS ARE NOT SUPPORTED YET");
            gl.DeleteShader(vertex); gl.DeleteShader(fragment); return result;
        } catch (...) { if (vertex) gl.DeleteShader(vertex); if (fragment) gl.DeleteShader(fragment); if (result) gl.DeleteProgram(result); throw; }
    }
    void ensure_copy(){
        if(copy_program)return;
        ShaderPass copy;copy.source="varying vec2 uv;\n#ifdef VERTEX\nattribute vec2 VertexCoord;attribute vec2 TexCoord;uniform mat4 MVPMatrix;void main(){gl_Position=MVPMatrix*vec4(VertexCoord,0.,1.);uv=TexCoord;}\n#else\nuniform sampler2D Texture;void main(){gl_FragColor=texture2D(Texture,uv);}\n#endif\n";
        copy_program=program(copy);
    }
    void blit(GLuint texture,float tx,float ty,int width,int height,const State& state,ShaderDestination destination,bool linear=false){
        ensure_copy();
        gl.BindFramebuffer(GL_FRAMEBUFFER,state.fbo);gl.Viewport(state.viewport[0],state.viewport[1],state.viewport[2],state.viewport[3]);
        if(state.enabled[5])gl.Enable(GL_FRAMEBUFFER_SRGB);else gl.Disable(GL_FRAMEBUFFER_SRGB);
        gl.BindVertexArray(vao);gl.BindBuffer(GL_ARRAY_BUFFER,vbo);gl.UseProgram(copy_program);
        gl.ActiveTexture(GL_TEXTURE0);gl.BindTexture(GL_TEXTURE_2D,texture);texture_settings(linear,false,"clamp_to_edge");
        gl.Uniform1i(gl.GetUniformLocation(copy_program,"Texture"),0);
        const float matrix[]={2,0,0,0,0,2,0,0,0,0,1,0,-1,-1,0,1};
        gl.UniformMatrix4fv(gl.GetUniformLocation(copy_program,"MVPMatrix"),1,GL_FALSE,matrix);
        const float left=destination.x,right=left+destination.width,top=1-destination.y,bottom=top-destination.height;
        // Resolve exact NEAREST texel-boundary interpolation consistently with
        // the native CPU reference. No intermediate subdivision or resampling.
        const float u=linear ? 0 : .0001f*tx/width,v=linear ? 0 : .0001f*ty/height;
        const float vertices[]={left,bottom,u,ty+v,right,bottom,tx+u,ty+v,left,top,u,v,right,top,tx+u,v};
        gl.BufferData(GL_ARRAY_BUFFER,sizeof(vertices),vertices,GL_STREAM_DRAW);
        GLint attributes=0;gl.GetIntegerv(GL_MAX_VERTEX_ATTRIBS,&attributes);
        for(GLint a=0;a<attributes;++a)gl.DisableVertexAttribArray(a);
        for(const auto& item:{std::pair<const char*,int>{"VertexCoord",0},{"TexCoord",2}}){
            const auto at=gl.GetAttribLocation(copy_program,item.first);gl.EnableVertexAttribArray(at);
            gl.VertexAttribPointer(at,2,GL_FLOAT,GL_FALSE,4*sizeof(float),reinterpret_cast<const void*>(std::size_t(item.second)*sizeof(float)));
        }
        gl.DrawArrays(GL_TRIANGLE_STRIP,0,4);
    }
};
ShaderPipeline::ShaderPipeline():impl_(new Impl) {}
ShaderPipeline::~ShaderPipeline() { clear(); if (impl_->available) { auto& gl=impl_->gl; if (impl_->copy_program) gl.DeleteProgram(impl_->copy_program); if (impl_->vao) gl.DeleteVertexArrays(1,&impl_->vao); if (impl_->vbo) gl.DeleteBuffers(1,&impl_->vbo); if (impl_->copy_fbo) gl.DeleteFramebuffers(1,&impl_->copy_fbo); } }
void ShaderPipeline::initialize(SDL_Renderer* renderer) {
    auto& p=*impl_; p.renderer=renderer; SDL_RendererInfo info{}; SDL_GetRendererInfo(renderer,&info);
    p.available=info.name && std::string(info.name)=="opengl" && SDL_GL_GetCurrentContext() && p.gl.load();
    if (p.available) { p.gl.GenVertexArrays(1,&p.vao); p.gl.GenBuffers(1,&p.vbo); p.gl.GenFramebuffers(1,&p.copy_fbo); }
}
bool ShaderPipeline::supported() const { return impl_->available; }
unsigned ShaderPipeline::passes() const { return static_cast<unsigned>(impl_->chain.size()); }
void ShaderPipeline::clear() { if (impl_->available) { impl_->discard(impl_->chain,impl_->lookups); impl_->reset_history(); } }
void ShaderPipeline::reset_temporal() { if (impl_->available) impl_->reset_history(); }
bool ShaderPipeline::load(const ShaderPlan& plan,std::string& error) {
    auto& p=*impl_; if (plan.passes.empty()) { clear(); error.clear(); return true; }
    if (!p.available) { error="GLSL REQUIRES THE OPENGL RENDERER / GPU SUPPORT"; return false; }
    SDL_RenderFlush(p.renderer); State state(p.gl); std::vector<Impl::Pass> passes; std::vector<Impl::Lookup> images;
    try {
        p.ensure_copy();
        for (const auto& item:plan.passes) { Impl::Pass pass; pass.info=item; wrap_mode(item.wrap); pass.program=p.program(item); passes.push_back(std::move(pass)); }
        for (const auto& item:plan.lookups) {
            int w=0,h=0,n=0; auto* pixels=stbi_load(item.path.string().c_str(),&w,&h,&n,4);
            if (!pixels) throw std::runtime_error("CANNOT LOAD SHADER TEXTURE "+item.path.filename().u8string());
            Impl::Lookup image; image.info=item; p.gl.GenTextures(1,&image.texture); images.push_back(image); p.gl.BindTexture(GL_TEXTURE_2D,image.texture);
            p.gl.TexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,w,h,0,GL_RGBA,GL_UNSIGNED_BYTE,pixels); stbi_image_free(pixels); p.texture_settings(item.linear,item.mipmap,item.wrap);
        }
        // Validate target formats and initial allocations before replacing the
        // old chain. Dimensions are re-evaluated when the game viewport changes.
        int source_w=0,source_h=0; SDL_RenderGetLogicalSize(p.renderer,&source_w,&source_h);
        if (!source_w || !source_h) { source_w=state.viewport[2]; source_h=state.viewport[3]; }
        std::uint64_t total_bytes=0;
        for (auto& pass:passes) {
            const auto w=scaled(pass.info.x,source_w,state.viewport[2]),h=scaled(pass.info.y,source_h,state.viewport[3]);
            total_bytes+=std::uint64_t(w)*h*(pass.info.framebuffer==ShaderFramebuffer::Float16 ? 8 : 4);
            if (total_bytes>256u*1024*1024) throw std::runtime_error("SHADER CHAIN TARGETS EXCEED 256 MB");
            p.target(pass,w,h); source_w=w; source_h=h;
        }
        p.discard(p.chain,p.lookups); p.reset_history(); p.chain=std::move(passes); p.lookups=std::move(images); error.clear(); return true;
    } catch (const std::exception& failure) { p.discard(passes,images); error=failure.what(); SDL_Log("GLSL shader: %s",error.c_str()); return false; }
}
bool ShaderPipeline::draw(SDL_Texture* input,int width,int height,std::uint64_t frame,std::string& error,ShaderDestination destination) {
    auto& p=*impl_; if (!p.available || p.chain.empty()) return false;
    SDL_RenderFlush(p.renderer); auto& gl=p.gl; State state(gl);
    try {
        destination=viewport_destination(p.renderer,state,destination);
        float tx=1,ty=1; if (SDL_GL_BindTexture(input,&tx,&ty)!=0) throw std::runtime_error(SDL_GetError());
        GLint source_id=0; gl.GetIntegerv(GL_TEXTURE_BINDING_2D,&source_id); SDL_GL_UnbindTexture(input);
        gl.BindTexture(GL_TEXTURE_2D,source_id); TextureParameters original_sampler(gl,source_id);
        if (frame< p.last_frame && p.last_frame!=~std::uint64_t(0)) p.reset_history();
        if (p.history_count && (p.history[0].width!=width || p.history[0].height!=height)) p.reset_history();
        const int texture_width=static_cast<int>(std::round(width/tx)),texture_height=static_cast<int>(std::round(height/ty));
        GLuint previous=static_cast<GLuint>(source_id); int source_width=width,source_height=height;
        std::uint64_t target_bytes=0;
        gl.BindVertexArray(p.vao); gl.BindBuffer(GL_ARRAY_BUFFER,p.vbo);
        GLint attributes=0; gl.GetIntegerv(GL_MAX_VERTEX_ATTRIBS,&attributes);
        for (unsigned index=0;index<p.chain.size();++index) {
            auto& pass=p.chain[index];
            const int viewport_width=std::max(1,static_cast<int>(std::lround(state.viewport[2]*destination.width)));
            const int viewport_height=std::max(1,static_cast<int>(std::lround(state.viewport[3]*destination.height)));
            const int out_width=scaled(pass.info.x,source_width,viewport_width),out_height=scaled(pass.info.y,source_height,viewport_height);
            target_bytes+=std::uint64_t(out_width)*out_height*(pass.info.framebuffer==ShaderFramebuffer::Float16 ? 8 : 4);
            if (target_bytes>256u*1024*1024) throw std::runtime_error("SHADER CHAIN TARGETS EXCEED 256 MB");
            p.target(pass,out_width,out_height);
            if (pass.info.framebuffer==ShaderFramebuffer::SRGB8) gl.Enable(GL_FRAMEBUFFER_SRGB); else gl.Disable(GL_FRAMEBUFFER_SRGB);
            gl.Viewport(0,0,out_width,out_height);
            gl.UseProgram(pass.program);
            const auto scalar=[&](const std::string& name,float value) { const auto at=gl.GetUniformLocation(pass.program,name.c_str()); if (at>=0) gl.Uniform1f(at,value); };
            const auto integer=[&](const std::string& name,int value) { const auto at=gl.GetUniformLocation(pass.program,name.c_str()); if (at>=0) gl.Uniform1i(at,value); };
            const auto size=[&](const std::string& name,int w,int h) { const auto at=gl.GetUniformLocation(pass.program,name.c_str()); if (at>=0) gl.Uniform2f(at,float(w),float(h)); };
            std::map<GLuint,int> units;
            const auto sampler=[&](const std::string& name,GLuint texture) {
                const auto at=gl.GetUniformLocation(pass.program,name.c_str()); if (at<0) return;
                if (!units.count(texture)) {
                    const auto unit=static_cast<int>(units.size()); if (unit>=static_cast<int>(state.textures.size())) throw std::runtime_error("SHADER EXCEEDS TEXTURE UNIT LIMIT");
                    units[texture]=unit; gl.ActiveTexture(GL_TEXTURE0+unit); gl.BindTexture(GL_TEXTURE_2D,texture);
                }
                gl.Uniform1i(at,units[texture]);
            };
            sampler("Texture",previous); sampler("rubyTexture",previous);
            gl.ActiveTexture(GL_TEXTURE0+(units.count(previous) ? units[previous] : 0)); gl.BindTexture(GL_TEXTURE_2D,previous); p.texture_settings(pass.info.linear,pass.info.mipmap,pass.info.wrap);
            size("InputSize",source_width,source_height); size("TextureSize",index ? source_width : texture_width,index ? source_height : texture_height);
            size("OutputSize",out_width,out_height); size("rubyInputSize",source_width,source_height); size("rubyTextureSize",index ? source_width : texture_width,index ? source_height : texture_height); size("rubyOutputSize",out_width,out_height);
            const int tick=static_cast<int>(frame%(pass.info.frame_mod ? pass.info.frame_mod : 2147483647u));
            integer("FrameCount",tick); integer("rubyFrameCount",tick); integer("FrameDirection",1); integer("FrameRotation",0);
            sampler("OrigTexture",source_id); size("OrigInputSize",width,height); size("OrigTextureSize",texture_width,texture_height);
            for (unsigned before=0;before<index;++before) {
                const auto& earlier=p.chain[before];
                for (const auto& prefix:{"Pass"+std::to_string(before+1),"PassPrev"+std::to_string(index-before),earlier.info.alias}) {
                    if (prefix.empty()) continue; sampler(prefix+"Texture",earlier.texture); size(prefix+"InputSize",earlier.width,earlier.height); size(prefix+"TextureSize",earlier.width,earlier.height);
                }
            }
            for (unsigned past=0;past<7;++past) {
                const auto prefix=past ? "Prev"+std::to_string(past) : "Prev";
                const auto& item=p.history[std::min(past+(p.last_frame==frame ? 1u : 0u),p.history_count ? p.history_count-1 : 0u)];
                sampler(prefix+"Texture",item.texture ? item.texture : static_cast<GLuint>(source_id)); size(prefix+"InputSize",width,height); size(prefix+"TextureSize",item.texture ? item.width : texture_width,item.texture ? item.height : texture_height);
            }
            for (const auto lookup_index:pass.info.lookup_indices) {
                if (lookup_index>=p.lookups.size()) throw std::runtime_error("INVALID SHADER LOOKUP INDEX");
                const auto& lookup=p.lookups[lookup_index]; sampler(lookup.info.name,lookup.texture);
            }
            for (const auto& parameter:pass.info.parameters) scalar(parameter.first,parameter.second);
            const float matrix[]={2,0,0,0, 0,2,0,0, 0,0,1,0, -1,-1,0,1};
            const auto mvp=gl.GetUniformLocation(pass.program,"MVPMatrix"); if (mvp>=0) gl.UniformMatrix4fv(mvp,1,GL_FALSE,matrix);
            const float right=index ? 1 : tx,bottom=index ? 1 : ty;
            const float v0=0,v1=bottom;
            const float vertices[]={0,0,0,v0,1,1,1,1, 1,0,right,v0,1,1,1,1, 0,1,0,v1,1,1,1,1, 1,1,right,v1,1,1,1,1};
            gl.BufferData(GL_ARRAY_BUFFER,sizeof(vertices),vertices,GL_STREAM_DRAW);
            for (GLint a=0;a<attributes;++a) gl.DisableVertexAttribArray(a);
            const auto attribute=[&](const std::string& name,int size,int offset) {
                const auto at=gl.GetAttribLocation(pass.program,name.c_str()); if (at>=0) { gl.EnableVertexAttribArray(at); gl.VertexAttribPointer(at,size,GL_FLOAT,GL_FALSE,8*sizeof(float),reinterpret_cast<const void*>(std::size_t(offset)*sizeof(float))); }
            };
            attribute("VertexCoord",2,0); attribute("TexCoord",2,2); attribute("Color",4,4); attribute("OrigTexCoord",2,2);
            for (unsigned n=1;n<=16;++n) { attribute("Pass"+std::to_string(n)+"TexCoord",2,2); attribute("PassPrev"+std::to_string(n)+"TexCoord",2,2); }
            for (unsigned n=0;n<7;++n) attribute((n ? "Prev"+std::to_string(n) : "Prev")+"TexCoord",2,2);
            for (const auto& earlier:p.chain) if (!earlier.info.alias.empty()) attribute(earlier.info.alias+"TexCoord",2,2);
            gl.DrawArrays(GL_TRIANGLE_STRIP,0,4);
            previous=pass.texture; source_width=pass.width; source_height=pass.height;
        }
        // Every specified pass uses its own declared target size; the stock
        // final blit fits that result to the original SDL game viewport.
        p.blit(previous,1,1,source_width,source_height,state,destination);
        if (frame!=p.last_frame) {
            auto reusable=p.history.back();
            for (unsigned n=7;n>0;--n) p.history[n]=p.history[n-1];
            p.history[0]=reusable; auto& target=p.history[0];
            if (!target.texture) gl.GenTextures(1,&target.texture); gl.BindTexture(GL_TEXTURE_2D,target.texture);
            if (target.width!=width || target.height!=height) { gl.TexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,width,height,0,GL_RGBA,GL_UNSIGNED_BYTE,nullptr); target.width=width; target.height=height; }
            p.texture_settings(false,false,"clamp_to_edge"); gl.BindFramebuffer(GL_FRAMEBUFFER,p.copy_fbo);
            gl.FramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,source_id,0);
            if (gl.CheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE) gl.CopyTexSubImage2D(GL_TEXTURE_2D,0,0,0,0,0,width,height);
            p.history_count=std::min(8u,p.history_count+1); p.last_frame=frame;
        }
        error.clear(); return true;
    } catch (const std::exception& failure) { error=failure.what(); SDL_Log("GLSL draw: %s",error.c_str()); return false; }
}
bool ShaderPipeline::copy(SDL_Texture* input,int width,int height,std::string& error,ShaderDestination destination){
    auto& p=*impl_;if(!p.available){error="OPENGL COPY UNAVAILABLE";return false;}
    if(!input || width<=0 || height<=0){error="INVALID COPY SOURCE";return false;}
    SDL_RenderFlush(p.renderer);auto& gl=p.gl;State state(gl);
    try{
        destination=viewport_destination(p.renderer,state,destination);
        float tx=1,ty=1;if(SDL_GL_BindTexture(input,&tx,&ty)!=0)throw std::runtime_error(SDL_GetError());
        GLint source=0;gl.GetIntegerv(GL_TEXTURE_BINDING_2D,&source);SDL_GL_UnbindTexture(input);
        gl.BindTexture(GL_TEXTURE_2D,source);TextureParameters sampler(gl,source);
        SDL_ScaleMode scale=SDL_ScaleModeNearest;SDL_GetTextureScaleMode(input,&scale);
        p.blit(source,tx,ty,width,height,state,destination,scale!=SDL_ScaleModeNearest);
        error.clear();return true;
    }catch(const std::exception& failure){error=failure.what();return false;}
}
}
