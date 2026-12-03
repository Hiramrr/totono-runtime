#pragma once
#include <squirrel.h>
#include <CoreGraphics/CoreGraphics.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

inline double tn_ease(int tempo, double p) {
    p = std::max(0.0, std::min(1.0, p));
    return tempo == 0 || tempo == 4 ? p : tempo & 1 ? p * p : 1 - (1 - p) * (1 - p);
}
struct TNTrack {
    std::array<double, 3> value {{0,0,0}}, from {{0,0,0}}, target {{0,0,0}};
    double duration = 0, elapsed = 0;
    int tempo = 0;
    bool active() const { return elapsed < duration; }
    void sample() { double p = duration > 0 ? tn_ease(tempo, elapsed / duration) : 1; for (int i=0;i<3;++i) value[i]=from[i]+(target[i]-from[i])*p; }
    void set(const std::array<double,3> &to, double ms, int curve) { from=value; target=to; duration=ms; elapsed=0; tempo=curve; if(ms==0)value=to; }
    void advance(double ms) { if(active()) { elapsed=std::min(duration,elapsed+ms); sample(); } }
    void seek(double ms) { elapsed=std::min(duration,ms); sample(); }
};
struct TNEffects {
    enum Kind { balance, hue, saturation, brightness, glow, radial, directional, level, ripple, rippleCenter, raster, rasterSpeed, lens, lensCenter, count };
    std::array<TNTrack,count> tracks;
    std::array<double,2> radialCenter {{0,0}}, direction {{0,0}};
    double ripplePhase=0, rasterPhase=0;
    bool dither=false;
    int ditherX=0, ditherY=0;
    std::string displacement, ditherFile;
    TNEffects() { tracks[level].value=tracks[level].from=tracks[level].target={{0,1,1}}; }
    void advance(double ms) { for(auto &t:tracks)t.advance(ms); ripplePhase+=tracks[ripple].value[2]*ms/1000; rasterPhase+=tracks[rasterSpeed].value[0]*ms/1000; }
    bool active() const;
};
// All returned images are retained; neutral effects retain the original image.
CGImageRef tn_effect_image(CGImageRef image, const TNEffects &effects, CGImageRef displacement=nullptr, CGImageRef dither=nullptr);
CGImageRef tn_blend_image(CGImageRef background,CGImageRef foreground,int mode,double alpha);
CGImageRef tn_shadow_image(CGImageRef image,int directions,double gap,double power,double exponent,double radius,const std::array<double,3> &color);
CGImageRef tn_blur_image(CGImageRef image, double radius);
CGImageRef tn_resource_image(HSQUIRRELVM vm, const std::string &path);
// Homogeneous screen coordinates, texture coordinates and perspective denominator.
struct TNVertex { double x,y,u,v,w,clip; TNVertex(double x=0,double y=0,double u=0,double v=0,double w=1):x(x),y(y),u(u),v(v),w(w),clip(w) {} };
void tn_draw_mesh(CGContextRef context, CGImageRef image, const std::vector<TNVertex> &vertices, const std::vector<unsigned> &indices, bool filtering, double nearW=0.001, double farW=1e30);
bool tn_camera_project(HSQUIRRELVM vm, const std::string &name, double x,double y,double z, TNVertex &vertex, double depth,double fov);
std::string tn_scene_camera(HSQUIRRELVM vm);
double tn_camera_far(HSQUIRRELVM vm,const std::string &name);
void tn_advance_cameras(HSQUIRRELVM vm, double seconds);
CGImageRef tn_apply_scene_effects(HSQUIRRELVM vm, CGImageRef image);
void tn_set_scene_effect(HSQUIRRELVM vm, double x,double y,double start,double end,double ms,int tempo);
SQInteger tn_effect_method(HSQUIRRELVM vm, TNEffects &effects, const char *method);
void tn_register_effect_methods(HSQUIRRELVM vm, SQFUNCTION dispatch);

inline double tn_shake_axis(double elapsed,double period,double amplitude,bool random,int interpolation,int beatTempo,int axis,uint32_t seed){
    double phase=elapsed/std::max(1.0,period);uint32_t beat=uint32_t(std::floor(phase));
    auto sample=[&](uint32_t n){if(!random)return n&1?-1.0:1.0;uint32_t v=seed^(n*0x9e3779b9u)^((axis+1)*0x85ebca6bu);v^=v>>16;v*=0x7feb352du;v^=v>>15;v*=0x846ca68bu;v^=v>>16;return (v>>8)/double(1<<24)*2-1;};
    double now=sample(beat);if(interpolation)now+=(sample(beat+1)-now)*tn_ease(beatTempo,phase-std::floor(phase));return now*amplitude;
}
