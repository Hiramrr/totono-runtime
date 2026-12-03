#include "Visual.h"
#include <ImageIO/ImageIO.h>
#include <stdexcept>
#include <cstdint>
#include <cstring>
std::vector<uint8_t> tn_load_resource(HSQUIRRELVM vm, const char *path);
namespace {
struct Pixels {
    size_t width,height;
    std::vector<uint8_t> data;
    Pixels(CGImageRef image):width(CGImageGetWidth(image)),height(CGImageGetHeight(image)) {
        if(!width||!height||width>16384||height>16384||width*height>64*1024*1024)throw std::runtime_error("Invalid effect image size");
        data.resize(width*height*4);
        auto space=CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
        auto c=CGBitmapContextCreate(data.data(),width,height,8,width*4,space,kCGImageAlphaPremultipliedLast); CGColorSpaceRelease(space);
        if(!c)throw std::runtime_error("Cannot allocate effect image");
        CGContextDrawImage(c,CGRectMake(0,0,width,height),image); CGContextRelease(c);
    }
    CGImageRef image() const {
        auto bytes=CFDataCreate(nullptr,data.data(),data.size()); auto provider=CGDataProviderCreateWithCFData(bytes); CFRelease(bytes);
        auto space=CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
        auto result=CGImageCreate(width,height,8,32,width*4,space,kCGImageAlphaPremultipliedLast,provider,nullptr,true,kCGRenderingIntentDefault);
        CGColorSpaceRelease(space); CGDataProviderRelease(provider);
        if(!result)throw std::runtime_error("Cannot create effect image");
        return result;
    }
    std::array<double,4> sample(double x,double y,bool linear=true,bool wrap=false) const {
        if(!std::isfinite(x)||!std::isfinite(y))return {{0,0,0,0}};
        if(wrap){x-=std::floor(x/width)*width;y-=std::floor(y/height)*height;}
        else {x=std::max(0.0,std::min(double(width-1),x));y=std::max(0.0,std::min(double(height-1),y));}
        size_t ix=size_t(x),iy=size_t(y),jx=wrap?(ix+1)%width:std::min(width-1,ix+1),jy=wrap?(iy+1)%height:std::min(height-1,iy+1);
        double fx=linear?x-ix:0,fy=linear?y-iy:0;
        std::array<double,4> out;
        for(int c=0;c<4;++c)out[c]=(1-fy)*((1-fx)*data[(iy*width+ix)*4+c]+fx*data[(iy*width+jx)*4+c])+fy*((1-fx)*data[(jy*width+ix)*4+c]+fx*data[(jy*width+jx)*4+c]);
        return out;
    }
};
inline double clamp(double x,double max=1){return std::max(0.0,std::min(max,x));}
void box(const uint8_t *from,uint8_t *to,size_t lines,size_t span,size_t stride,size_t step,int radius) {
    for(size_t l=0;l<lines;++l)for(int c=0;c<4;++c){
        auto in=from+l*stride+c;auto out=to+l*stride+c;
        auto at=[&](long i){return in[std::max<long>(0,std::min<long>(span-1,i))*step];};
        long sum=0;for(int i=-radius;i<=radius;++i)sum+=at(i);
        for(size_t i=0;i<span;++i){out[i*step]=uint8_t((sum+radius)/(2*radius+1));sum+=at(i+radius+1)-at(long(i)-radius);}
    }
}
}
CGImageRef tn_resource_image(HSQUIRRELVM vm,const std::string &path) {
    if(path.empty()||path=="null")return nullptr;
    auto bytes=tn_load_resource(vm,path.c_str());auto data=CFDataCreate(nullptr,bytes.data(),bytes.size());
    auto source=CGImageSourceCreateWithData(data,nullptr); CFRelease(data);
    auto image=source?CGImageSourceCreateImageAtIndex(source,0,nullptr):nullptr;if(source)CFRelease(source);
    if(!image)throw std::runtime_error("Effect resource is not an image: "+path);
    return image;
}
CGImageRef tn_blur_image(CGImageRef image,double sigma) {
    if(sigma<0.5)return CGImageRetain(image);
    Pixels p(image); std::vector<uint8_t> scratch(p.data.size());
    int radius=std::min(128,int(std::lround((std::sqrt(4*sigma*sigma+1)-1)/2)));
    for(int n=0;n<3;++n){box(p.data.data(),scratch.data(),p.height,p.width,p.width*4,4,radius);box(scratch.data(),p.data.data(),p.width,p.height,4,p.width*4,radius);}
    return p.image();
}
bool TNEffects::active() const {
    for(int i=0;i<count;++i) {
        auto neutral=i==level?std::array<double,3>{{0,1,1}}:std::array<double,3>{{0,0,0}};
        if(tracks[i].value!=neutral)return true;
    }
    return !displacement.empty()||dither;
}
CGImageRef tn_effect_image(CGImageRef image,const TNEffects &fx,CGImageRef displacement,CGImageRef dither) {
    if(!fx.active())return CGImageRetain(image);
    Pixels source(image),out(image);auto &t=fx.tracks;
    std::vector<Pixels> maps; if(displacement)maps.emplace_back(displacement);if(dither)maps.emplace_back(dither);
    double hue=t[TNEffects::hue].value[0];
    double satur=std::max(0.0,1+t[TNEffects::saturation].value[0]),bright=t[TNEffects::brightness].value[0];
    double rotate=t[TNEffects::raster].value[0]*M_PI/180,rx=std::cos(rotate),ry=std::sin(rotate);
    auto sample=[&](double x,double y){
        auto &r=t[TNEffects::ripple].value;auto &center=t[TNEffects::rippleCenter].value;
        double dx=x-center[0],dy=y-center[1],len=std::hypot(dx,dy);
        if(r[0]!=0&&len>1e-6){double shift=r[0]*std::sin(len*r[1]*2*M_PI/std::max(source.width,source.height)-fx.ripplePhase);x+=dx/len*shift;y+=dy/len*shift;}
        auto &ras=t[TNEffects::raster].value;
        if(ras[1]!=0){double shift=ras[1]*std::sin((x*ry+y*rx)*ras[2]*2*M_PI/std::max(source.width,source.height)+fx.rasterPhase);x+=rx*shift;y-=ry*shift;}
        auto &lens=t[TNEffects::lens].value;auto &lc=t[TNEffects::lensCenter].value;
        dx=x-lc[0];dy=y-lc[1];len=std::hypot(dx,dy);
        if(lens[0]!=0&&lens[1]>0&&len<lens[1]){double factor=std::exp(clamp(std::abs(lens[0]),10)*(lens[0]>0?-1:1)*(1-len/lens[1]));x=lc[0]+dx*factor;y=lc[1]+dy*factor;}
        if(displacement){auto m=maps[0].sample(x/source.width*maps[0].width,y/source.height*maps[0].height);double a=std::max(1.0,m[3]);if(m[3]>0){x+=(m[0]/a-.5)*32;y+=(m[1]/a-.5)*32;}}
        return source.sample(x,y);
    };
    for(size_t y=0;y<source.height;++y)for(size_t x=0;x<source.width;++x){
        auto pixel=sample(x,y);
        double radial=t[TNEffects::radial].value[0],directional=t[TNEffects::directional].value[0];
        if(radial!=0||directional!=0){std::array<double,4> sum{{0,0,0,0}};const int taps=12;
            for(int n=0;n<taps;++n){double step=double(n)/(taps-1)-.5;double dx=(x-fx.radialCenter[0])*radial*.08+fx.direction[0]*directional,dy=(y-fx.radialCenter[1])*radial*.08+fx.direction[1]*directional;auto p=sample(x+dx*step,y+dy*step);for(int c=0;c<4;++c)sum[c]+=p[c]/taps;}pixel=sum;}
        double a=pixel[3];if(a>0){double r=pixel[0]/a,g=pixel[1]/a,b=pixel[2]/a;
            double maximum=std::max({r,g,b}),minimum=std::min({r,g,b}),chroma=maximum-minimum,h=0;
            if(chroma>1e-9){h=maximum==r?(g-b)/chroma:maximum==g?2+(b-r)/chroma:4+(r-g)/chroma;h/=6;}
            h+=hue;h-=std::floor(h);double saturation=maximum>0?chroma/maximum:0;saturation=clamp(saturation*satur);
            double value=clamp(maximum+bright),c=value*saturation,h6=h*6,x=c*(1-std::abs(std::fmod(h6,2)-1)),m=value-c;
            double rgb[3];if(h6<1){rgb[0]=c;rgb[1]=x;rgb[2]=0;}else if(h6<2){rgb[0]=x;rgb[1]=c;rgb[2]=0;}else if(h6<3){rgb[0]=0;rgb[1]=c;rgb[2]=x;}else if(h6<4){rgb[0]=0;rgb[1]=x;rgb[2]=c;}else if(h6<5){rgb[0]=x;rgb[1]=0;rgb[2]=c;}else{rgb[0]=c;rgb[1]=0;rgb[2]=x;}for(auto &channel:rgb)channel+=m;
            auto &lev=t[TNEffects::level].value;
            for(int c=0;c<3;++c){double value=rgb[c]+t[TNEffects::balance].value[c];value=std::pow(clamp((value-lev[0])/std::max(.0001,lev[1]-lev[0])),1/std::max(.0001,lev[2]));pixel[c]=clamp(value)*a;}
        }
        if(fx.dither){static const int matrix[16]={0,8,2,10,12,4,14,6,3,11,1,9,15,7,13,5};double threshold=(matrix[((y+fx.ditherY)&3)*4+((x+fx.ditherX)&3)]+.5)/16;
            if(dither){auto &m=maps.back();threshold=m.sample(x+fx.ditherX,y+fx.ditherY,false,true)[0]/255;}
            for(int c=0;c<3;++c)pixel[c]=clamp(std::floor(clamp(pixel[c]/std::max(1.0,a))*15+threshold)/15)*a;
        }
        for(int c=0;c<4;++c)out.data[(y*source.width+x)*4+c]=uint8_t(std::lround(clamp(pixel[c],255)));
    }
    double glow=t[TNEffects::glow].value[0];
    if(glow!=0){auto base=out.image(),blur=tn_blur_image(base,8);CGImageRelease(base);Pixels bloom(blur);CGImageRelease(blur);for(size_t i=0;i<out.data.size();i+=4)for(int c=0;c<3;++c)out.data[i+c]=uint8_t(clamp(out.data[i+c]+bloom.data[i+c]*glow,out.data[i+3]));}
    return out.image();
}
// Clip before dividing by depth, so quads crossing the near plane stay finite.
void tn_draw_mesh(CGContextRef context,CGImageRef image,const std::vector<TNVertex> &vertices,const std::vector<unsigned> &indices,bool filtering,double nearW,double farW) {
    Pixels source(image);struct Triangle{TNVertex p[3];};std::vector<Triangle> triangles;
    double left=1e30,top=1e30,right=-1e30,bottom=-1e30;
    for(size_t i=0;i+2<indices.size();i+=3){std::vector<TNVertex> poly;
        for(int j=0;j<3;++j){if(indices[i+j]>=vertices.size())throw std::runtime_error("Invalid mesh index");poly.push_back(vertices[indices[i+j]]);}
        for(int plane=0;plane<2;++plane){std::vector<TNVertex> clipped;if(poly.empty())break;
            auto inside=[&](const TNVertex &p){return plane?p.clip<=farW:p.clip>=nearW;};
            for(size_t j=0;j<poly.size();++j){auto a=poly[j],b=poly[(j+1)%poly.size()];bool ia=inside(a),ib=inside(b);if(ia)clipped.push_back(a);if(ia!=ib){double w=plane?farW:nearW,k=(w-a.clip)/(b.clip-a.clip);TNVertex point{a.x+(b.x-a.x)*k,a.y+(b.y-a.y)*k,a.u+(b.u-a.u)*k,a.v+(b.v-a.v)*k,a.w+(b.w-a.w)*k};point.clip=w;clipped.push_back(point);}}
            poly=std::move(clipped);
        }
        for(size_t j=1;j+1<poly.size();++j){Triangle tri{{poly[0],poly[j],poly[j+1]}};
            for(auto &p:tri.p){p.x/=p.w;p.y/=p.w;if(!std::isfinite(p.x)||!std::isfinite(p.y))throw std::runtime_error("Nonfinite mesh projection");left=std::min(left,p.x);top=std::min(top,p.y);right=std::max(right,p.x);bottom=std::max(bottom,p.y);}triangles.push_back(tri);}
    }
    if(triangles.empty())return;
    auto clip=CGContextGetClipBoundingBox(context);left=std::max(std::floor(left),std::floor(clip.origin.x));top=std::max(std::floor(top),std::floor(clip.origin.y));right=std::min(std::ceil(right),std::ceil(CGRectGetMaxX(clip)));bottom=std::min(std::ceil(bottom),std::ceil(CGRectGetMaxY(clip)));
    if(right<=left||bottom<=top)return;size_t width=size_t(right-left),height=size_t(bottom-top);
    if(width>16384||height>16384||width*height>64*1024*1024)throw std::runtime_error("Mesh render limit exceeded");
    std::vector<uint8_t> pixels(width*height*4);std::vector<double> depth(width*height,1e30);
    auto edge=[](const TNVertex &a,const TNVertex &b,double x,double y){return (b.x-a.x)*(y-a.y)-(b.y-a.y)*(x-a.x);};
    for(auto &t:triangles){auto &a=t.p[0],&b=t.p[1],&c=t.p[2];double area=edge(a,b,c.x,c.y);if(std::abs(area)<1e-9)continue;
        int x0=int(std::max(left,std::floor(std::min({a.x,b.x,c.x})))),x1=int(std::min(right,std::ceil(std::max({a.x,b.x,c.x})))),y0=int(std::max(top,std::floor(std::min({a.y,b.y,c.y})))),y1=int(std::min(bottom,std::ceil(std::max({a.y,b.y,c.y}))));
        for(int y=y0;y<y1;++y)for(int x=x0;x<x1;++x){double l0=edge(b,c,x+.5,y+.5)/area,l1=edge(c,a,x+.5,y+.5)/area,l2=1-l0-l1;if(l0< -1e-8||l1< -1e-8||l2< -1e-8)continue;
            double inv=l0/a.w+l1/b.w+l2/c.w;if(inv<=0)continue;size_t at=size_t(y-top)*width+size_t(x-left);double distance=(l0*a.clip/a.w+l1*b.clip/b.w+l2*c.clip/c.w)/inv;if(distance>=depth[at])continue;
            double u=(l0*a.u/a.w+l1*b.u/b.w+l2*c.u/c.w)/inv,v=(l0*a.v/a.w+l1*b.v/b.w+l2*c.v/c.w)/inv;
            auto p=source.sample(u*source.width-.5,v*source.height-.5,filtering,true);for(int channel=0;channel<4;++channel)pixels[at*4+channel]=uint8_t(std::lround(p[channel]));depth[at]=distance;
        }
    }
    auto space=CGColorSpaceCreateWithName(kCGColorSpaceSRGB);auto bitmap=CGBitmapContextCreate(pixels.data(),width,height,8,width*4,space,kCGImageAlphaPremultipliedLast);CGColorSpaceRelease(space);
    if(!bitmap)throw std::runtime_error("Cannot allocate mesh render target");auto result=CGBitmapContextCreateImage(bitmap);CGContextRelease(bitmap);
    CGContextSaveGState(context);CGContextTranslateCTM(context,left,top+height);CGContextScaleCTM(context,1,-1);CGContextDrawImage(context,CGRectMake(0,0,width,height),result);CGContextRestoreGState(context);CGImageRelease(result);
}
namespace {
double argument(HSQUIRRELVM vm,int i){SQFloat v;if((sq_gettype(vm,i)!=OT_FLOAT&&sq_gettype(vm,i)!=OT_INTEGER)||SQ_FAILED(sq_getfloat(vm,i,&v))||!std::isfinite(v)||std::abs(v)>1e9)throw std::runtime_error("Expected bounded finite effect number");return v;}
std::string textArgument(HSQUIRRELVM vm,int i){const char *s=nullptr;if(SQ_FAILED(sq_getstring(vm,i,&s))||sq_getsize(vm,i)>4096||std::strlen(s)!=size_t(sq_getsize(vm,i)))throw std::runtime_error("Invalid effect resource name");return s==std::string("null")?std::string():std::string(s);}
void count(HSQUIRRELVM vm,int n){if(sq_gettop(vm)!=n+1)throw std::runtime_error("Wrong effect argument count");}
int curve(HSQUIRRELVM vm,int i){if(sq_gettype(vm,i)==OT_NULL)return 0;auto n=argument(vm,i);if(n<0||n>60||n!=std::floor(n))throw std::runtime_error("Invalid effect tempo");return int(n);}
double time(HSQUIRRELVM vm,int i){auto n=argument(vm,i);if(n<0||n>86400000)throw std::runtime_error("Invalid effect duration");return n;}
void results(HSQUIRRELVM vm,const std::array<double,3> &values,int n){sq_pushroottable(vm);for(int i=0;i<n;++i){auto key="SQMATH_RET_"+std::to_string(i+1);sq_pushstring(vm,key.c_str(),-1);sq_pushfloat(vm,values[i]);sq_newslot(vm,-3,SQFalse);}sq_pop(vm,1);}
struct EffectName{const char *name;TNEffects::Kind kind;int n;};
const EffectName effectNames[]={
    {"ColorBalance",TNEffects::balance,3},{"ColorHue",TNEffects::hue,1},{"ColorSaturation",TNEffects::saturation,1},{"ColorBrightness",TNEffects::brightness,1},{"ColorGlow",TNEffects::glow,1},
    {"RadialBlur",TNEffects::radial,1},{"DirectionalBlur",TNEffects::directional,1},{"ColorLevel",TNEffects::level,3},{"Ripple",TNEffects::ripple,3},{"Raster",TNEffects::raster,3},{"Lens",TNEffects::lens,2}};
}
SQInteger tn_effect_method(HSQUIRRELVM vm,TNEffects &fx,const char *raw) {
    std::string method(raw);auto &t=fx.tracks;
    if(method=="setDisplacementMap"){count(vm,1);fx.displacement=textArgument(vm,2);return 0;}
    if(method=="setDither"){count(vm,4);auto enable=argument(vm,2),x=argument(vm,3),y=argument(vm,4);if((enable!=0&&enable!=1)||x!=std::floor(x)||y!=std::floor(y))throw std::runtime_error("Invalid dither settings");auto path=textArgument(vm,5);fx.dither=enable!=0;fx.ditherX=int(x);fx.ditherY=int(y);fx.ditherFile=path;return 0;}
    if(method=="setRipplePhase"||method=="setRasterPhase"){count(vm,1);(method=="setRipplePhase"?fx.ripplePhase:fx.rasterPhase)=argument(vm,2);return 0;}
    if(method=="getRipplePhase"||method=="getRasterPhase"){count(vm,0);sq_pushfloat(vm,method=="getRipplePhase"?fx.ripplePhase:fx.rasterPhase);return 1;}
    if(method=="getRadialBlurCenter"||method=="getDirectionalBlurDirection"||method=="getRippleCenter"||method=="getLensCenter"){
        count(vm,0);auto v=method=="getRadialBlurCenter"?fx.radialCenter:method=="getDirectionalBlurDirection"?fx.direction:std::array<double,2>{{t[method=="getRippleCenter"?TNEffects::rippleCenter:TNEffects::lensCenter].value[0],t[method=="getRippleCenter"?TNEffects::rippleCenter:TNEffects::lensCenter].value[1]}};results(vm,{{v[0],v[1],0}},2);return 0;}
    const struct {const char *name;TNEffects::Kind kind;int index;} values[]={
        {"RadialBlurPower",TNEffects::radial,0},{"DirectionalBlurPower",TNEffects::directional,0},{"ColorLevelMin",TNEffects::level,0},{"ColorLevelMax",TNEffects::level,1},{"ColorLevelPower",TNEffects::level,2},
        {"RipplePower",TNEffects::ripple,0},{"RippleFrequency",TNEffects::ripple,1},{"RippleSpeed",TNEffects::ripple,2},{"RasterRotate",TNEffects::raster,0},{"RasterPower",TNEffects::raster,1},{"RasterFrequency",TNEffects::raster,2},{"RasterSpeed",TNEffects::rasterSpeed,0},{"LensPower",TNEffects::lens,0},{"LensRadius",TNEffects::lens,1}};
    for(auto &v:values)if(method==std::string("get")+v.name){count(vm,0);sq_pushfloat(vm,t[v.kind].value[v.index]);return 1;}
    for(auto &item:effectNames){std::string name(item.name);auto &track=t[item.kind];
        if(method=="get"+name){count(vm,0);if(item.n==1){sq_pushfloat(vm,track.value[0]);return 1;}results(vm,track.value,item.n);return 0;}
        if(method=="get"+name+"Timer"){count(vm,0);sq_pushinteger(vm,track.elapsed);return 1;}
        if(method=="set"+name+"Timer"){count(vm,1);auto ms=time(vm,2);track.seek(ms);if(item.kind==TNEffects::ripple)t[TNEffects::rippleCenter].seek(ms);if(item.kind==TNEffects::lens)t[TNEffects::lensCenter].seek(ms);if(item.kind==TNEffects::raster)t[TNEffects::rasterSpeed].seek(ms);return 0;}
        if(method!="set"+name)continue;
        if(item.kind==TNEffects::radial||item.kind==TNEffects::directional){count(vm,6);std::array<double,2> vec{{argument(vm,2),argument(vm,3)}};auto start=argument(vm,4),end=argument(vm,5),ms=time(vm,6);int tempo=curve(vm,7);(item.kind==TNEffects::radial?fx.radialCenter:fx.direction)=vec;track.value={{start,0,0}};track.set({{end,0,0}},ms,tempo);return 0;}
        if(item.kind==TNEffects::ripple||item.kind==TNEffects::lens){int n=item.kind==TNEffects::ripple?7:6;count(vm,n);std::array<double,3> center{{argument(vm,2),argument(vm,3),0}},to{{0,0,0}};for(int i=0;i<item.n;++i)to[i]=argument(vm,4+i);auto ms=time(vm,n);int tempo=curve(vm,n+1);if(item.kind==TNEffects::lens&&to[1]<0)throw std::runtime_error("Negative lens radius");track.set(to,ms,tempo);t[item.kind==TNEffects::ripple?TNEffects::rippleCenter:TNEffects::lensCenter].set(center,ms,tempo);return 0;}
        if(item.kind==TNEffects::raster){count(vm,6);std::array<double,3> to{{argument(vm,2),argument(vm,3),argument(vm,4)}};auto speed=argument(vm,5),ms=time(vm,6);int tempo=curve(vm,7);track.set(to,ms,tempo);t[TNEffects::rasterSpeed].set({{speed,0,0}},ms,tempo);return 0;}
        count(vm,item.n+2);std::array<double,3> to{{0,0,0}};for(int i=0;i<item.n;++i)to[i]=argument(vm,2+i);auto ms=time(vm,item.n+2);int tempo=curve(vm,item.n+3);if(item.kind==TNEffects::level&&(to[1]<=to[0]||to[2]<=0))throw std::runtime_error("Invalid colour levels");track.set(to,ms,tempo);return 0;
    }
    throw std::runtime_error("Unknown pixel effect "+method);
}
void tn_register_effect_methods(HSQUIRRELVM vm,SQFUNCTION dispatch) {
    std::vector<std::string> names;
    for(auto &item:effectNames)for(auto prefix:{"get","set"}){names.push_back(std::string(prefix)+item.name);names.push_back(std::string(prefix)+item.name+"Timer");}
    for(auto name:{"setDisplacementMap","setDither","setRipplePhase","setRasterPhase","getRipplePhase","getRasterPhase","getRadialBlurCenter","getDirectionalBlurDirection","getRippleCenter","getLensCenter","getRadialBlurPower","getDirectionalBlurPower","getColorLevelMin","getColorLevelMax","getColorLevelPower","getRipplePower","getRippleFrequency","getRippleSpeed","getRasterRotate","getRasterPower","getRasterFrequency","getRasterSpeed","getLensPower","getLensRadius"})names.push_back(name);
    for(auto &name:names){sq_pushstring(vm,name.c_str(),-1);sq_pushstring(vm,name.c_str(),-1);sq_newclosure(vm,dispatch,1);sq_setnativeclosurename(vm,-1,name.c_str());sq_newslot(vm,-3,SQFalse);}
}

CGImageRef tn_shadow_image(CGImageRef image,int directions,double gap,double power,double exponent,double radius,const std::array<double,3> &color){
    if(!directions||power<=0)return CGImageRetain(image);
    auto blurred=tn_blur_image(image,radius);Pixels source(image),shadow(blurred);CGImageRelease(blurred);
    for(size_t y=0;y<source.height;++y)for(size_t x=0;x<source.width;++x){
        double a=0;
        for(int bit=0;bit<4;++bit)if(directions&(1<<bit)){
            double sx=double(x)+(bit==0?gap:bit==1?-gap:0),sy=double(y)+(bit==2?gap:bit==3?-gap:0);
            if(sx>=0&&sx<source.width&&sy>=0&&sy<source.height)a=std::max(a,shadow.sample(sx,sy)[3]/255);
        }
        a=std::pow(a,std::max(.001,exponent))*power;size_t i=(y*source.width+x)*4;double front=source.data[i+3]/255.0,behind=a*(1-front);
        for(int c=0;c<3;++c)source.data[i+c]=uint8_t(std::lround(clamp(source.data[i+c]+color[c]*behind*255,255)));
        source.data[i+3]=uint8_t(std::lround(clamp(front+behind)*255));
    }
    return source.image();
}

CGImageRef tn_blend_image(CGImageRef background,CGImageRef foreground,int mode,double alpha){
    Pixels back(background),front(foreground);if(back.width!=front.width||back.height!=front.height)throw std::runtime_error("Blend dimensions differ");
    auto burn=[](double b,double s){return s>0?1-std::min(1.0,(1-b)/s):0;};
    auto dodge=[](double b,double s){return s<1?std::min(1.0,b/(1-s)):1;};
    for(size_t i=0;i<back.data.size();i+=4){double ab=back.data[i+3]/255.0,as=front.data[i+3]/255.0*alpha;
        for(int c=0;c<3;++c){double b=ab>0?back.data[i+c]/255.0/ab:0,s=front.data[i+3]>0?front.data[i+c]/double(front.data[i+3]):0,mix=0;
            if(mode==3)mix=std::max(0.0,b-s);
            else if(mode==8)mix=std::min(1.0,b+s);
            else if(mode==10)mix=std::max(0.0,b+s-1);
            else if(mode==14)mix=clamp(b+2*s-1);
            else if(mode==15)mix=s<.5?std::min(b,2*s):std::max(b,2*s-1);
            else {mix=s<.5?burn(b,2*s):dodge(b,2*s-1);if(mode==16)mix=mix>=.5?1:0;}
            double out=(1-as)*b*ab+(1-ab)*s*as+as*ab*mix;back.data[i+c]=uint8_t(std::lround(clamp(out)*255));
        }
        back.data[i+3]=uint8_t(std::lround(clamp(as+ab*(1-as))*255));
    }return back.image();
}
