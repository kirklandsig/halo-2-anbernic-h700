// Shader interface between the port's material generator and the Mali GLES 3.1 driver.
#include <spirv_glsl.hpp>
#include <string>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <stdexcept>
using namespace spirv_cross;
using std::string;
using std::to_string;
// Vertex buffers pack material inputs and the original depth planes.
static string fetch(int slot){
    if(slot<6)return "h2Attr"+to_string(slot+1);
    if(slot==9)return "vec4(h2Attr8.y,0,0,0)";
    if(slot==8)return "vec4(h2Attr8.x,0,0,0)";
    if(slot==7||slot==22)return "h2Attr7";
    throw std::runtime_error("unexpected input to hardware sampling path");
}
extern "C" int h2_cross(const uint32_t *spv, size_t n,int limit,char **out,int native_depth){
    try{
        CompilerGLSL glsl(spv,n);
        auto opt=glsl.get_common_options();
        opt.es=true;
        opt.version=310;
        opt.enable_420pack_extension=false;
        glsl.set_common_options(opt);
        auto res=glsl.get_shader_resources();
        for(auto &in:res.stage_inputs) {
            auto slot=glsl.get_decoration(in.id,spv::DecorationLocation);
            if(slot>22)throw std::runtime_error("unknown input record");
            glsl.set_name(in.id,"h2V"+to_string(slot)+"x");
        }
        string fs=glsl.compile();
        if(getenv("H2_HALF_SIZE")){
            const string from="gl_FragCoord";
            const string to="vec4(gl_FragCoord.xy*2.0,gl_FragCoord.zw)";
            for(size_t p=0;(p=fs.find(from,p))!=string::npos;p+=to.size())
                fs.replace(p,from.size(),to);
        }
        string vs="#version 310 es\nprecision highp float;\n";
        for(int i=0;i<9;++i)
            vs+="layout(location="+to_string(i)+") in highp "+(i==8?"vec2 ":"vec4 ")+"h2Attr"+to_string(i)+";\n";
        string body="void main(){\n gl_Position=vec4(h2Attr0.xy*(h2Attr0.w/2048.0),0.0,h2Attr0.w);\n";
        if(native_depth){
            // Experimental perspective depth. Keep the exact clip W and
            // projected XY. The device clips both planes before shading.
            if(fs.find("gl_FragDepth")!=string::npos)throw std::runtime_error("depth conflict");
            vs+="layout(std140,binding=4) uniform DepthPlanes {highp vec4 planes[54];};\n";
            vs+="invariant gl_Position;\n";
            body+=" highp float n=max(planes[21].y,1.0);\n";
            body+=" highp float f=max(planes[21].z,n+1.0);\n";
            body+=" gl_Position.z=h2Attr0.w-2.0*n*((f-h2Attr0.w)/(f-n));\n";
        }
        int pos=0;

        for(int pass=0;pass<2;pass++)for(int i=0;i<23;i++){
            const bool flat=(i>=6&&i!=9);
            if(flat!=(pass==1)) continue;
            const string var="h2V"+to_string(i)+"x";
            size_t p=fs.find(var);
            if(p==string::npos)continue;
            size_t a=fs.rfind('\n',p)+1,b=fs.find('\n',p);
            if(b==string::npos || fs.find("in highp vec4 "+var+";",a)>p)throw std::runtime_error("unknown shader syntax");
            if(fs.find(var,b)==string::npos){fs.erase(a,b-a+1);continue;}
            if(pos>=limit)throw std::runtime_error("varying limit");
            string prefix="layout(location = "+to_string(pos++)+") "+(flat?"flat ":"");
            // Allow reduced precision only for clamped colours and fog.
            // Keep projection, depth, shadows and all texture coordinates precise.
            string prec=(getenv("H2_MEDIUM") && (i==0 || i==1 || i==9))?"mediump ":"highp ";
            fs.replace(a,b-a,prefix+"in "+prec+"vec4 "+var+";");
            vs+=prefix+"out "+prec+"vec4 "+var+";\n";
            body+=" "+var+"="+fetch(i)+";\n";
        }
        vs+=body+"}\n";
        out[0]=strdup(vs.c_str());
        out[1]=strdup(fs.c_str());
        return out[0]&&out[1];
    }catch(const std::exception &e){fprintf(stderr,"cross %s\n",e.what());return 0;}
}
#ifdef OFFLINE
#include <vector>
int main(int argc,char **argv){
    for(int i=1;i<argc;++i){
        string input=argv[i];
        FILE *f=fopen(input.c_str(),"rb");
        if(!f)return 1;
        fseek(f,0,SEEK_END);
        size_t words=ftell(f)/4;
        rewind(f);
        std::vector<uint32_t> code(words);
        if(fread(code.data(),4,words,f)!=words)return 2;
        fclose(f);
        char *sources[2]={};
        FILE *opt=fopen((input+".w").c_str(),"rb");
        int native_depth=opt!=nullptr;
        if(opt)fclose(opt);
        if(!h2_cross(code.data(),words,16,sources,native_depth)){fprintf(stderr,"cross failed %s\n",argv[i]);return 3;}
        for(int j=0;j<2;j++){
            FILE *o=fopen((input+(j?".frag":".vert")).c_str(),"wb");
            if(!o)return 4;
            fputs(sources[j],o);
            free(sources[j]);
            fclose(o);
        }
    }
    return 0;
}
#endif
