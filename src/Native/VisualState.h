#pragma once
#include "Visual.h"
#include <ImageIO/ImageIO.h>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <type_traits>

// Native graphics state follows the script callbacks in TNF3. TNF2 has no such tail.
struct TNVisualState {
    bool loading=false;
    std::vector<uint8_t> bytes;
    size_t position=0;int revision=2;
    TNVisualState()=default;
    explicit TNVisualState(std::vector<uint8_t> data):loading(true),bytes(std::move(data)){}
    void native(){uint64_t marker=0x3253564e;if(loading){revision=1;if(bytes.size()-position>=4){uint64_t probe=0;for(size_t i=0;i<4;++i)probe|=uint64_t(bytes[position+i])<<(8*i);if(probe==marker){position+=4;revision=2;}}}else word(marker,4);}
    void word(uint64_t &v,size_t size){
        if(loading){if(size>bytes.size()-position)throw std::runtime_error("Truncated visual state");v=0;for(size_t i=0;i<size;++i)v|=uint64_t(bytes[position++])<<(i*8);}
        else {if(bytes.size()+size>64*1024*1024)throw std::runtime_error("Visual state size limit exceeded");for(size_t i=0;i<size;++i)bytes.push_back(uint8_t(v>>(i*8)));}
    }
    template<class T> typename std::enable_if<std::is_integral<T>::value>::type field(T &v){uint64_t n=uint64_t(v);word(n,sizeof(T));v=T(n);}
    void field(double &v){uint64_t n;memcpy(&n,&v,8);word(n,8);memcpy(&v,&n,8);if(!std::isfinite(v)||std::abs(v)>1e12)throw std::runtime_error("Invalid visual state number");}
    void field(std::string &s){uint32_t n=uint32_t(s.size());field(n);if(n>1024*1024)throw std::runtime_error("Visual string limit exceeded");if(loading){if(n>bytes.size()-position)throw std::runtime_error("Truncated visual string");s.assign(bytes.begin()+position,bytes.begin()+position+n);position+=n;if(s.find('\0')!=std::string::npos)throw std::runtime_error("NUL in visual string");}else bytes.insert(bytes.end(),s.begin(),s.end());}
    template<class T,size_t N> void field(std::array<T,N> &v){for(auto &x:v)field(x);}
    template<class T,size_t N> void field(T (&v)[N]){for(auto &x:v)field(x);}
    template<class T> void field(std::vector<T> &v){uint32_t n=uint32_t(v.size());field(n);if(n>4096)throw std::runtime_error("Visual collection limit exceeded");if(loading)v.resize(n);for(auto &x:v)field(x);}
    template<class A,class B> void field(std::pair<A,B> &v){fields(v.first,v.second);}
    void field(TNTrack &t){fields(t.value,t.from,t.target,t.duration,t.elapsed,t.tempo);if(t.duration<0||t.duration>86400000||t.elapsed<0||t.elapsed>t.duration||t.tempo<0||t.tempo>60)throw std::runtime_error("Invalid visual track");}
    void field(TNEffects &f){fields(f.tracks,f.radialCenter,f.direction,f.ripplePhase,f.rasterPhase,f.dither,f.ditherX,f.ditherY,f.displacement,f.ditherFile);}
    void fields(){}
    template<class T,class... Rest> void fields(T &v,Rest &...rest){field(v);fields(rest...);}
    void image(CGImageRef &image){
        std::vector<uint8_t> data;
        if(!loading&&image){auto png=CFDataCreateMutable(nullptr,0);auto dest=CGImageDestinationCreateWithData(png,CFSTR("public.png"),1,nullptr);if(!dest){CFRelease(png);throw std::runtime_error("Cannot encode visual image");}CGImageDestinationAddImage(dest,image,nullptr);bool ok=CGImageDestinationFinalize(dest);CFRelease(dest);if(ok)data.assign(CFDataGetBytePtr(png),CFDataGetBytePtr(png)+CFDataGetLength(png));CFRelease(png);if(!ok)throw std::runtime_error("Cannot encode visual image");}
        uint32_t size=uint32_t(data.size());field(size);if(size>64*1024*1024)throw std::runtime_error("Visual image size limit exceeded");
        if(loading){if(size>bytes.size()-position)throw std::runtime_error("Truncated visual image");CGImageRef result=nullptr;if(size){auto raw=CFDataCreate(nullptr,bytes.data()+position,size);auto source=CGImageSourceCreateWithData(raw,nullptr);CFRelease(raw);if(source){auto props=CGImageSourceCopyPropertiesAtIndex(source,0,nullptr);int w=0,h=0;if(props){auto width=CFDictionaryGetValue(props,kCGImagePropertyPixelWidth),height=CFDictionaryGetValue(props,kCGImagePropertyPixelHeight);if(width&&height){CFNumberGetValue((CFNumberRef)width,kCFNumberIntType,&w);CFNumberGetValue((CFNumberRef)height,kCFNumberIntType,&h);}CFRelease(props);}if(w>0&&h>0&&w<=16384&&h<=16384&&uint64_t(w)*h<=64*1024*1024)result=CGImageSourceCreateImageAtIndex(source,0,nullptr);CFRelease(source);}if(!result)throw std::runtime_error("Invalid visual image");}position+=size;if(image)CGImageRelease(image);image=result;}
        else {if(bytes.size()+size>64*1024*1024)throw std::runtime_error("Visual state size limit exceeded");bytes.insert(bytes.end(),data.begin(),data.end());}
    }
    void finish(){if(loading&&position!=bytes.size())throw std::runtime_error("Trailing visual state bytes");}
};
bool tn_sprite_visual_state(HSQUIRRELVM vm,SQInteger index,TNVisualState &state);
bool tn_text_visual_state(HSQUIRRELVM vm,SQInteger index,TNVisualState &state);
bool tn_camera_visual_state(HSQUIRRELVM vm,SQInteger index,TNVisualState &state);
void tn_scene_visual_state(HSQUIRRELVM vm,TNVisualState &state);

SQInteger tn_visual_serialize(HSQUIRRELVM vm);
SQInteger tn_visual_deserialize(HSQUIRRELVM vm);
bool &tn_visual_file_callbacks(HSQUIRRELVM vm);
