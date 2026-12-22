#include "../src/host/shader_preset.hpp"
#include <fstream>
#include <iostream>
#include <cstdlib>
using namespace golgo::host;
void check(bool okay,const std::string& message) { if (!okay) { std::cerr<<message<<'\n'; std::exit(1); } }
int main(int argc,char** argv) {
    namespace fs=std::filesystem; check(argc>1,"provide a fresh fixture directory"); const fs::path root=argv[1]; fs::create_directories(root/"common");
    std::ofstream(root/"common/helper.inc")<<"// included helper\n";
    std::ofstream(root/"test.glsl")<<"#include \"common/helper.inc\"\n#pragma parameter AMOUNT \"Amount\" 0.5 0.0 1.0 0.1\n";
    std::ofstream(root/"base.glslp")<<"shaders=2\nshader0=\"test.glsl\"\nshader1=\"test.glsl\"\nscale_type0=source\nscale0=2\nfilter_linear0=true\nAMOUNT=0.75\n";
    std::ofstream(root/"derived.glslp")<<"#reference \"base.glslp\"\nAMOUNT=0.25\n";
    ShaderPlan plan; std::string error;
    check(load_shader_plan(root,{"derived.glslp","test.glsl"},plan,error),error);
    check(plan.passes.size()==3 && plan.passes[0].linear && plan.passes[0].x.value==2,"preset pass order and scaling");
    check(plan.passes[0].parameters["AMOUNT"]==0.25f && plan.passes[0].source.find("included helper")!=std::string::npos,"preset inheritance, parameters and includes");
    check(plan.passes[2].x.kind==ShaderScaleKind::Viewport,"standalone GLSL defaults to viewport");
    const auto previous=plan.passes.size();
    std::ofstream(root/"invalid.glslp")<<"shaders=1\nshader0=\"../outside.glsl\"\n";
    check(!load_shader_plan(root,{"invalid.glslp"},plan,error) && plan.passes.size()==previous,"bad preset rolls back");
    std::ofstream(root/"recursive.glsl")<<"#include \"recursive.glsl\"\n";
    check(!load_shader_plan(root,{"recursive.glsl"},plan,error),"include cycle rejected");
    std::ofstream(root/"unsupported.glslp")<<"shaders=1\nshader0=\"test.glsl\"\nfeedback_pass=0\n";
    check(!load_shader_plan(root,{"unsupported.glslp"},plan,error),"unsupported framebuffer is explicit");
    std::ofstream(root/"bad-number.glslp")<<"shaders=nan\n"; check(!load_shader_plan(root,{"bad-number.glslp"},plan,error),"nonfinite count rejected");
    check(shader_catalog(root).size()>=6,"recursive file catalog");
    std::ofstream(root/"lut-a.glslp")<<"shaders=1\nshader0=\"test.glsl\"\ntextures=\"LUT\"\nLUT=\"a.png\"\n";
    std::ofstream(root/"lut-b.glslp")<<"shaders=1\nshader0=\"test.glsl\"\ntextures=\"LUT\"\nLUT=\"b.png\"\n";
    check(load_shader_plan(root,{"lut-a.glslp","lut-b.glslp"},plan,error),error);
    check(plan.lookups.size()==2 && plan.passes[0].lookup_indices==std::vector<unsigned>{0} && plan.passes[1].lookup_indices==std::vector<unsigned>{1},"appended presets keep separate LUT namespaces");
    std::cout<<"GLSL preset inheritance, includes, ordered passes, parameters, scaling and atomic failure passed\n";
}
