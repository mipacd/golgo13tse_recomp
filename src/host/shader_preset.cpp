#include "shader_preset.hpp"
#include <algorithm>
#include <cmath>
#include <fstream>
#include <regex>
#include <sstream>
#include <stdexcept>
namespace golgo::host {
namespace {
namespace fs=std::filesystem;
using Settings=std::map<std::string,std::pair<std::string,fs::path>>;
std::string trim(std::string text) {
    const auto begin=text.find_first_not_of(" \t\r\n"); if (begin==std::string::npos) return {};
    text=text.substr(begin,text.find_last_not_of(" \t\r\n")-begin+1);
    if (text.size()>=2 && text.front()=='"' && text.back()=='"') text=text.substr(1,text.size()-2);
    return text;
}
fs::path resource(const fs::path& root,const fs::path& parent,const std::string& name) {
    const auto target=fs::absolute(parent/fs::u8path(name)).lexically_normal();
    const auto relative=target.lexically_relative(root);
    if (relative.empty() || *relative.begin()==".." || relative.is_absolute()) throw std::runtime_error("SHADER RESOURCE MUST BE INSIDE SHADERS DIRECTORY");
    return target;
}
std::string read(const fs::path& path) {
    std::ifstream input(path,std::ios::binary);
    if (!input) throw std::runtime_error("CANNOT READ "+path.filename().u8string());
    std::string value((std::istreambuf_iterator<char>(input)),{});
    if (value.size()>4*1024*1024) throw std::runtime_error("SHADER SOURCE IS TOO LARGE");
    return value;
}
std::string source(const fs::path& root,const fs::path& path,unsigned depth=0) {
    if (depth>24) throw std::runtime_error("RECURSIVE SHADER INCLUDE");
    std::istringstream stream(read(path)); std::string line,result;
    const std::regex include(R"inc(^\s*#include\s+"([^"]+)"\s*$)inc"); std::smatch match;
    while (std::getline(stream,line)) {
        if (std::regex_match(line,match,include)) result+=source(root,resource(root,path.parent_path(),match[1]),depth+1);
        else result+=line+'\n';
    }
    return result;
}
void preset(const fs::path& root,const fs::path& path,Settings& settings,unsigned depth=0) {
    if (depth>16) throw std::runtime_error("RECURSIVE SHADER PRESET");
    std::istringstream stream(read(path)); std::string line; Settings local;
    while (std::getline(stream,line)) {
        line=trim(line); if (line.empty() || line[0]==';') continue;
        if (line.rfind("#reference",0)==0) { preset(root,resource(root,path.parent_path(),trim(line.substr(10))),settings,depth+1); continue; }
        if (line[0]=='#') continue;
        const auto equals=line.find('='); if (equals==std::string::npos) throw std::runtime_error("INVALID SHADER PRESET LINE");
        auto value=line.substr(equals+1); bool quote=false;
        for (std::size_t i=0;i<value.size();++i) { if (value[i]=='"') quote=!quote; else if (!quote && value[i]=='#') { value.resize(i); break; } }
        local[trim(line.substr(0,equals))]={trim(value),path.parent_path()};
    }
    for (const auto& entry:local) settings[entry.first]=entry.second;
}
float number(const std::string& value) {
    std::size_t length=0; const auto result=std::stof(value,&length);
    if (length!=value.size() || !std::isfinite(result)) throw std::runtime_error("INVALID SHADER NUMBER"); return result;
}
bool flag(const std::string& value) { return value=="true" || value=="1"; }
ShaderScale scale(const std::string& kind,float value) {
    if (value<=0 || value>16384) throw std::runtime_error("INVALID SHADER SCALE");
    if (kind=="source") return {ShaderScaleKind::Source,value};
    if (kind=="viewport") return {ShaderScaleKind::Viewport,value};
    if (kind=="absolute") return {ShaderScaleKind::Absolute,value};
    throw std::runtime_error("UNSUPPORTED SHADER SCALE TYPE");
}
}
std::vector<std::string> shader_catalog(const fs::path& directory) {
    std::vector<std::string> result; std::error_code error;
    for (fs::recursive_directory_iterator it(directory,fs::directory_options::skip_permission_denied,error),end; !error && it!=end; it.increment(error)) {
        if (!it->is_regular_file()) continue;
        const auto ext=it->path().extension(); if (ext==".glsl" || ext==".glslp") result.push_back(it->path().lexically_relative(directory).generic_u8string());
    }
    std::sort(result.begin(),result.end()); return result;
}
bool load_shader_plan(const fs::path& directory,const std::vector<std::string>& selections,ShaderPlan& output,std::string& error) {
    try {
        const auto root=fs::absolute(directory).lexically_normal(); ShaderPlan plan;
        for (const auto& selection:selections) {
            const auto first_pass=plan.passes.size();
            const auto path=resource(root,root,selection); Settings settings;
            const auto ext=path.extension();
            if (ext==".glslp") preset(root,path,settings);
            else if (ext==".glsl") settings={{"shaders",{"1",root}},{"shader0",{selection,root}}};
            else throw std::runtime_error("SELECT A GLSL OR GLSLP FILE");
            const auto get=[&](const std::string& key,std::string fallback) { const auto found=settings.find(key); return found==settings.end() ? fallback : found->second.first; };
            if (number(get("feedback_pass","-1"))>=0) throw std::runtime_error("FEEDBACK FRAMEBUFFER PRESETS ARE NOT SUPPORTED YET");
            const float raw_count=number(get("shaders","0"));
            if (raw_count<1 || raw_count>16) throw std::runtime_error("SHADER CHAIN SUPPORTS 1 TO 16 PASSES");
            const auto count=static_cast<unsigned>(raw_count);
            if (raw_count!=count || count<1 || count>16 || plan.passes.size()+count>16) throw std::runtime_error("SHADER CHAIN SUPPORTS 1 TO 16 PASSES");
            for (unsigned index=0;index<count;++index) {
                const auto suffix=std::to_string(index); const auto setting=settings.find("shader"+suffix);
                if (setting==settings.end()) throw std::runtime_error("PRESET IS MISSING A SHADER PASS");
                ShaderPass pass; pass.path=resource(root,setting->second.second,setting->second.first); pass.source=source(root,pass.path);
                const bool fp=flag(get("float_framebuffer"+suffix,"false")),srgb=flag(get("srgb_framebuffer"+suffix,"false"));
                if (fp && srgb) throw std::runtime_error("SHADER TARGET CANNOT BE BOTH FLOAT AND SRGB");
                pass.framebuffer=fp ? ShaderFramebuffer::Float16 : srgb ? ShaderFramebuffer::SRGB8 : ShaderFramebuffer::RGBA8;
                pass.linear=flag(get("filter_linear"+suffix,"false")); pass.mipmap=flag(get("mipmap_input"+suffix,"false"));
                pass.alias=get("alias"+suffix,""); pass.wrap=get("wrap_mode"+suffix,"clamp_to_edge");
                const auto kind=get("scale_type"+suffix,index+1==count ? "viewport" : "source");
                const auto factor=number(get("scale"+suffix,"1"));
                pass.x=scale(get("scale_type_x"+suffix,kind),number(get("scale_x"+suffix,std::to_string(factor))));
                pass.y=scale(get("scale_type_y"+suffix,kind),number(get("scale_y"+suffix,std::to_string(factor))));
                const auto frame_mod=number(get("frame_count_mod"+suffix,"0"));
                if (frame_mod<0 || frame_mod>2147483520.0f || std::floor(frame_mod)!=frame_mod) throw std::runtime_error("INVALID FRAME COUNT MODULUS");
                pass.frame_mod=static_cast<unsigned>(frame_mod);
                const std::regex parameter(R"param(#pragma\s+parameter\s+(\w+)\s+"[^"]*"\s+([-+.0-9eE]+)\s+([-+.0-9eE]+)\s+([-+.0-9eE]+)\s+([-+.0-9eE]+))param");
                for (auto it=std::sregex_iterator(pass.source.begin(),pass.source.end(),parameter);it!=std::sregex_iterator();++it) {
                    const auto name=(*it)[1].str(); const auto low=number((*it)[3]),high=number((*it)[4]);
                    if (high<low) throw std::runtime_error("INVALID SHADER PARAMETER RANGE");
                    pass.parameters[name]=std::clamp(number(get(name,(*it)[2])),low,high);
                }
                std::istringstream overrides(get("parameters","")); std::string parameter_name;
                while (std::getline(overrides,parameter_name,';')) {
                    parameter_name=trim(parameter_name);
                    if (!parameter_name.empty() && !pass.parameters.count(parameter_name) && settings.count(parameter_name)) pass.parameters[parameter_name]=number(get(parameter_name,"0"));
                }
                plan.passes.push_back(std::move(pass));
            }
            std::istringstream names(get("textures","")); std::string name;
            while (std::getline(names,name,';')) {
                name=trim(name); if (name.empty()) continue; const auto item=settings.find(name);
                if (item==settings.end()) throw std::runtime_error("MISSING SHADER LOOKUP TEXTURE");
                plan.lookups.push_back({name,resource(root,item->second.second,item->second.first),flag(get(name+"_linear","true")),flag(get(name+"_mipmap","false")),get(name+"_wrap_mode","clamp_to_edge")});
                for (auto i=first_pass;i<plan.passes.size();++i) plan.passes[i].lookup_indices.push_back(static_cast<unsigned>(plan.lookups.size()-1));
            }
        }
        output=std::move(plan); error.clear(); return true;
    } catch (const std::exception& failure) { error=failure.what(); return false; }
}
}
