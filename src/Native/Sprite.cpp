#include <squirrel.h>
#include "VisualState.h"
#include <CoreGraphics/CoreGraphics.h>
#include <ImageIO/ImageIO.h>
#include <vector>
#include <array>
#include <string>
#include <algorithm>
#include <stdexcept>
#include <cmath>
#include <cstring>
#include <cerrno>
#include <cstdio>
#include <unistd.h>

int tn_open_save_write(HSQUIRRELVM vm, const char *path);
std::vector<void *> &tn_sprites(HSQUIRRELVM vm);
std::vector<uint8_t> tn_load_resource(HSQUIRRELVM vm, const char *path);
int tn_screen_width(HSQUIRRELVM vm);
int tn_screen_height(HSQUIRRELVM vm);
double tn_mouse_x(HSQUIRRELVM vm);
double tn_mouse_y(HSQUIRRELVM vm);
int tn_mouse_left(HSQUIRRELVM vm);
CGImageRef tn_render_sprites(HSQUIRRELVM vm, int width, int height);
CGImageRef tn_render_surface_texts(HSQUIRRELVM vm,CGImageRef background,int width,int height,const char *name);
const std::string &tn_movie_root(HSQUIRRELVM vm);
void *tn_movie_open(const char *videoPath, const char *audioPath, double *width, double *height, double *duration);
void tn_movie_close(void *movie);
void tn_movie_play(void *movie, bool loop);
void tn_movie_pause(void *movie);
void tn_movie_stop(void *movie);
void tn_movie_seek(void *movie, double seconds);
void tn_movie_set_loop(void *movie, bool loop);
void tn_movie_set_volume(void *movie, double volume);
bool tn_movie_playing(void *movie);
bool tn_movie_paused(void *movie);
double tn_movie_time(void *movie);
double tn_movie_duration(void *movie);
CGImageRef tn_movie_advance(void *movie, double seconds);
namespace {
char spriteTag;
char renderTargetTag;
char maskTag;
double tempoProgress(int tempo, double p);
// One timed action over up to three components (rotation, scroll, a vertex offset or a vertex colour).
using Track = TNTrack;
struct Sprite {
    std::vector<void *> *registry;
    std::string name;
    double width = 0, height = 0, x = 0, y = 0, z = 0, alpha = 1, scaleX = 1, scaleY = 1, timeScale = 1, pivotX = 0, pivotY = 0;
    double fadeFrom=1,fadeTarget=1,fadeDuration=0,fadeElapsed=0;
    int fadeTempo=0;
    double moveFromX=0,moveFromY=0,moveFromZ=0,moveTargetX=0,moveTargetY=0,moveTargetZ=0,moveDuration=0,moveElapsed=0;
    int moveTempo=0;
    double scaleFromX=1,scaleFromY=1,scaleTargetX=1,scaleTargetY=1,scaleDuration=0,scaleElapsed=0;
    int scaleTempo=0;
    int priority = 0;
    int actionCompatibleMode = 0;
    CGBlendMode blend = kCGBlendModeNormal;int blendMode=1;
    bool erased = false;
    bool captureActive = false;
    bool filtering = true;
    bool target = false;
    // Render targets come in two kinds: a surface composes the sprites assigned to it, a capture grabs the screen beneath it.
    bool capture = false;
    // A clip sprite shows a rectangle of a surface (created from "suf://name").
    std::string clipSource;
    double clipX = 0, clipY = 0;
    bool mask = false;
    bool diffuseOnly = false;
    bool delayRendering = false;
    std::string copyTarget,customShader;std::vector<double> customParameters;
    // Name of the mask (stencil, window) that limits where this sprite shows.
    std::string maskName;
    std::string surface;
    std::string linkParent;
    std::string camera;
    double cameraDepth = 0, cameraFov = 0;
    bool hasCamera = false,spatial3D=false;
    struct BezPoint { double x,y,z; };
    std::vector<BezPoint> bezier;
    double bezDuration = 0, bezElapsed = 0;
    int bezTempo = 0;
    std::array<std::array<double, 3>, 4> colors {{{{1,1,1}},{{1,1,1}},{{1,1,1}},{{1,1,1}}}};
    std::array<Track, 4> colorTracks;
    // Degrees around x, y and z; the 2D renderer turns z and foreshortens x and y.
    Track rotation, scroll;
    // Rule-image wipe (transition): coverage level in wipe.value[0], the rule's luminance in wipeRule.
    Track wipe;
    double shakeFrom[2] = {0, 0}, shakeTo[2] = {0, 0}, shakePeriod = 17, shakeDuration = 0, shakeElapsed = 0, shakeX = 0, shakeY = 0;
    int shakeTempo = 0,shakeInterpolation=0,shakeBeatTempo=0;
    long shakeBeat = -1;
    bool shakeRandom = false;
    uint32_t shakeSeed = 0x2545F491;
    double wipeSoftness = 0;
    std::string wipeFile;
    std::vector<uint8_t> wipeRule;
    size_t wipeWidth = 0, wipeHeight = 0;
    std::array<Track, 4> vertexMoves;
    double centerX = 0, centerY = 0;
    bool hasCenter = false;
    int clickable = 0, clickableMode = 0, changeCursor = 0;
    double movieVolume = 1;
    void *movie = nullptr;
    bool movieLoop = false;
    CGImageRef image = nullptr;
    // Image multiplied by the vertex colours, cached until the image or the colours change.
    CGImageRef shaded = nullptr, shadedSource = nullptr;
    std::array<std::array<double, 3>, 4> shadedColors;
    // Pixel effects, each with a power of 0...1 that can change over time: shading softens the picture (a blur whose
    // reach grows with the level), the others grade its colours.
    Track shade, sepia, negaposi, mono;
    double shadeLevel = 0, shadeDensity = 1, monoCb = 0, monoCr = 0;
    CGImageRef effected = nullptr, effectedSource = nullptr;
    std::vector<double> effectedKey;
    TNEffects effects;
    int splitRows=1,splitColumns=1; double splitLink=0; uint32_t splitSeed=1; bool splitRegular=true;
    TNTrack splitProgress;
    struct SplitAction { std::vector<std::pair<std::string,double>> values; };
    std::vector<SplitAction> splitActions;
    int trailMax=0; double trailAlpha=0,trailLatency=0,trailClock=0; bool trailBehind=true;
    struct Trail { CGImageRef image; CGAffineTransform transform; }; std::vector<Trail> trails;
    Sprite() { for (auto &track : colorTracks) track.value = {{1,1,1}}; wipe.value = {{1,0,0}}; }
    ~Sprite() {
        registry->erase(std::remove(registry->begin(), registry->end(), this), registry->end());
        if (image) CGImageRelease(image); if (shaded) CGImageRelease(shaded); if (shadedSource) CGImageRelease(shadedSource);
        if (effected) CGImageRelease(effected); if (effectedSource) CGImageRelease(effectedSource);
        if (movie) tn_movie_close(movie);
        for(auto &trail:trails)CGImageRelease(trail.image);
    }
};
SQInteger release(SQUserPointer p, SQInteger) { delete static_cast<Sprite *>(p); return 0; }
Sprite &sprite(HSQUIRRELVM vm) {
    SQUserPointer p = nullptr;
    for (auto tag : {&spriteTag, &renderTargetTag, &maskTag}) {
        SQUserPointer q = nullptr;
        if (SQ_SUCCEEDED(sq_getinstanceup(vm, 1, &q, tag)) && q) { p = q; break; }
    }
    if (!p) throw std::runtime_error("Invalid SQSprite instance");
    return *static_cast<Sprite *>(p);
}
void args(HSQUIRRELVM vm, int n) {
    if (sq_gettop(vm) == n + 1) return;
    // Name the calling script function: the same message can come from two hundred methods.
    std::string where; SQStackInfos caller;
    if (SQ_SUCCEEDED(sq_stackinfos(vm, 1, &caller)) && caller.funcname) where = std::string(" (from ") + caller.funcname + " line " + std::to_string(caller.line) + ", got " + std::to_string(sq_gettop(vm) - 1) + ", expected " + std::to_string(n) + ")";
    throw std::runtime_error("Wrong SQSprite argument count" + where);
}
double number(HSQUIRRELVM vm, int n) {
    SQFloat value;
    if ((sq_gettype(vm, n) != OT_FLOAT && sq_gettype(vm, n) != OT_INTEGER) || SQ_FAILED(sq_getfloat(vm, n, &value)) || !std::isfinite(value)) throw std::runtime_error("Expected finite sprite number");
    return value;
}
double duration(HSQUIRRELVM vm, int n) {
    auto value = number(vm, n);
    if (value < 0 || value > 86400000) throw std::runtime_error("Invalid sprite action duration");
    return value;
}
// ponytail: Axl/Dxl easing enum is 0 linear plus 1...60 (odd accel, even decel); Dxl2 stays linear per existing tests. Curves are quadratic approximations until an engine capture maps them.
double tempoProgress(int tempo, double p) {
    if (tempo == 0 || tempo == 4) return p;
    if (tempo & 1) return p * p;
    return 1 - (1 - p) * (1 - p);
}
int tempo(HSQUIRRELVM vm, int n) {
    if (sq_gettype(vm, n) == OT_NULL) return 0;
    auto value = number(vm, n);
    if (value != std::floor(value) || value < 0 || value > 60) throw std::runtime_error("Invalid fade or unsupported tempo");
    return (int)value;
}
SQInteger construct(HSQUIRRELVM vm) {
    args(vm,1); const char *name = nullptr;
    if (SQ_FAILED(sq_getstring(vm,2,&name)) || !*name || sq_getsize(vm,2)>256 || strlen(name)!=(size_t)sq_getsize(vm,2)) throw std::runtime_error("Invalid sprite name");
    SQUserPointer p = nullptr;
    if (SQ_FAILED(sq_getinstanceup(vm,1,&p,&spriteTag)) || p) throw std::runtime_error("Sprite already initialized");
    auto &registry = tn_sprites(vm);
    if (registry.size() >= 4096) throw std::runtime_error("Sprite limit reached");
    auto s = new Sprite; s->registry = &registry; s->name = name; registry.push_back(s);
    sq_setinstanceup(vm,1,s); sq_setreleasehook(vm,1,release); return 0;
}
void dimensions(double w, double h) { if (w<=0 || h<=0 || w>16384 || h>16384 || w*h>64*1024*1024) throw std::runtime_error("Invalid sprite dimensions"); }
SQInteger createColor(HSQUIRRELVM vm) {
    args(vm,5); auto &s=sprite(vm); auto w=number(vm,2),h=number(vm,3);
    // ponytail: camera pivots use 0x0 color rects as transform nodes; render skips them.
    if(w<0||h<0||w>16384||h>16384||w*h>64*1024*1024) throw std::runtime_error("Invalid sprite dimensions");
    std::array<double,3> color {{number(vm,4),number(vm,5),number(vm,6)}};
    for(auto v:color) if(v<0||v>1) throw std::runtime_error("Sprite color outside 0...1");
    if(s.image) { CGImageRelease(s.image); s.image=nullptr; }
    s.width=w; s.height=h; s.colors.fill(color); for(auto &track:s.colorTracks){track=Track();track.value=color;} sq_pushinteger(vm,0); return 1;
}
SQInteger create(HSQUIRRELVM vm) {
    args(vm,5); const char *path=nullptr;
    if(SQ_FAILED(sq_getstring(vm,2,&path)) || strlen(path)!=(size_t)sq_getsize(vm,2)) throw std::runtime_error("Invalid image path");
    auto x=number(vm,3),y=number(vm,4),w=number(vm,5),h=number(vm,6);
    if(x==-1)x=0;if(y==-1)y=0;if(w==-1)w=0;if(h==-1)h=0;
    if(x<0||y<0||w<0||h<0) throw std::runtime_error("Invalid sprite source rectangle");
    if(!strncmp(path,"suf://",6)) {
        // A live window onto a surface; the renderer fills the image from the surface on every frame.
        auto &s=sprite(vm); std::string source(path+6);
        if(source.empty()||source.size()>256) throw std::runtime_error("Invalid surface name");
        for(auto pointer:tn_sprites(vm)) { auto &other=*static_cast<Sprite *>(pointer); if(other.target&&other.name==source) { if(w==0)w=other.width-x; if(h==0)h=other.height-y; break; } }
        // The surface may not exist yet (or any more); the clip then covers the screen area and stays empty until it does.
        if(w<=0) w=std::max(1.0,tn_screen_width(vm)-x); if(h<=0) h=std::max(1.0,tn_screen_height(vm)-y);
        if(w>16384||h>16384) throw std::runtime_error("Surface clip is too large");
        if(s.image) { CGImageRelease(s.image); s.image=nullptr; }
        s.clipSource=source; s.clipX=x; s.clipY=y; s.width=w; s.height=h;
        sq_pushinteger(vm,0); return 1;
    }
    std::vector<uint8_t> bytes;
    try { bytes=tn_load_resource(vm,path); }
    catch(const std::exception &error) {
        // The scripts name a few images the game never shipped (e2112a asks for a "sad" pose that does not exist).
        // Like the original engine, report failure and leave the sprite empty instead of stopping the story.
        if(strncmp(error.what(),"Missing game resource",21)) throw;
        auto &s=sprite(vm); if(s.image) { CGImageRelease(s.image); s.image=nullptr; } s.width=0; s.height=0; s.clipSource.clear();
        sq_pushinteger(vm,-1); return 1;
    }
    auto data=CFDataCreate(nullptr,bytes.data(),bytes.size());
    auto source=CGImageSourceCreateWithData(data,nullptr); CFRelease(data);
    if(!source) throw std::runtime_error("Cannot decode sprite image");
    auto properties=CGImageSourceCopyPropertiesAtIndex(source,0,nullptr);
    int pixelWidth=0,pixelHeight=0;
    if(properties) {
        auto widthValue=CFDictionaryGetValue(properties,kCGImagePropertyPixelWidth),heightValue=CFDictionaryGetValue(properties,kCGImagePropertyPixelHeight);
        if(widthValue&&CFGetTypeID(widthValue)==CFNumberGetTypeID())CFNumberGetValue((CFNumberRef)widthValue,kCFNumberIntType,&pixelWidth);
        if(heightValue&&CFGetTypeID(heightValue)==CFNumberGetTypeID())CFNumberGetValue((CFNumberRef)heightValue,kCFNumberIntType,&pixelHeight);
        CFRelease(properties);
    }
    if(pixelWidth<=0||pixelHeight<=0||pixelWidth>16384||pixelHeight>16384||int64_t(pixelWidth)*pixelHeight>64*1024*1024) {CFRelease(source);throw std::runtime_error("Sprite image exceeds pixel limits");}
    auto image=CGImageSourceCreateImageAtIndex(source,0,nullptr); CFRelease(source);
    if(!image) throw std::runtime_error("Cannot decode sprite pixels");
    if(w==0) w=CGImageGetWidth(image)-x; if(h==0) h=CGImageGetHeight(image)-y;
    if(w<=0||h<=0||x+w>CGImageGetWidth(image)||y+h>CGImageGetHeight(image)||w*h>64*1024*1024) { CGImageRelease(image); throw std::runtime_error("Sprite rectangle outside image"); }
    auto crop=CGImageCreateWithImageInRect(image,CGRectMake(x,y,w,h)); CGImageRelease(image);
    if(!crop) throw std::runtime_error("Cannot crop sprite");
    auto &s=sprite(vm); if(s.image) CGImageRelease(s.image); s.image=crop; s.width=w; s.height=h; s.clipSource.clear();
    sq_pushinteger(vm,0); return 1;
}
SQInteger createScreen(HSQUIRRELVM vm) {
    args(vm,4);auto x=number(vm,2),y=number(vm,3),w=number(vm,4),h=number(vm,5);
    auto screenWidth=tn_screen_width(vm),screenHeight=tn_screen_height(vm);
    if(x==-1)x=0;if(y==-1)y=0;if(w==-1)w=0;if(h==-1)h=0;
    if(w==0)w=screenWidth-x;if(h==0)h=screenHeight-y;
    if(x<0||y<0||w<=0||h<=0||x+w>screenWidth||y+h>screenHeight)throw std::runtime_error("Invalid screen capture rectangle: "+std::to_string(x)+","+std::to_string(y)+","+std::to_string(w)+","+std::to_string(h));
    auto &s=sprite(vm);auto erased=s.erased;s.erased=true;CGImageRef screen;
    try{screen=tn_render_sprites(vm,screenWidth,screenHeight);}catch(...){s.erased=erased;throw;}
    s.erased=erased;
    auto crop=CGImageCreateWithImageInRect(screen,CGRectMake(x,y,w,h));CGImageRelease(screen);
    if(!crop)throw std::runtime_error("Cannot capture screen rectangle");
    if(s.image)CGImageRelease(s.image);s.image=crop;s.width=w;s.height=h;s.colors.fill({{1,1,1}});
    for(auto &track:s.colorTracks){track=Track();track.value={{1,1,1}};}
    sq_pushinteger(vm,0);return 1;
}
SQInteger setColor(HSQUIRRELVM vm) {
    args(vm,6); auto i=number(vm,2); auto time=duration(vm,6); auto curve=tempo(vm,7);
    if(i!=floor(i)||i < -1||i>3) throw std::runtime_error("Invalid sprite vertex");
    std::array<double,3> color {{number(vm,3),number(vm,4),number(vm,5)}};
    for(auto v:color) if(v<0||v>1) throw std::runtime_error("Sprite color outside 0...1");
    auto &s=sprite(vm);
    for(int vertex=0;vertex<4;++vertex) if(i<0||i==vertex) { s.colorTracks[vertex].value=s.colors[vertex]; s.colorTracks[vertex].set(color,time,curve); s.colors[vertex]=s.colorTracks[vertex].value; }
    return 0;
}
SQInteger getColor(HSQUIRRELVM vm) {
    args(vm,1); auto index=number(vm,2);
    if(index!=floor(index)||index < -1||index>3) throw std::runtime_error("Invalid sprite vertex");
    sq_pushroottable(vm);
    int count=index<0?4:1;
    for(int i=0;i<count;++i) for(int channel=0;channel<4;++channel) {
        auto name="SQMATH_RET_"+std::to_string(i*4+channel+1);
        sq_pushstring(vm,name.c_str(),-1);
        sq_pushfloat(vm,channel==3?sprite(vm).alpha:sprite(vm).colors[index<0?i:int(index)][channel]);
        sq_newslot(vm,-3,SQFalse);
    }
    sq_pop(vm,1); return 0;
}
SQInteger priority(HSQUIRRELVM vm) { args(vm,1); auto v=number(vm,2); if(v!=floor(v)||v < -2147483648.0||v>2147483647.0) throw std::runtime_error("Invalid sprite priority"); sprite(vm).priority=v; return 0; }
SQInteger getPriority(HSQUIRRELVM vm) { args(vm,0); sq_pushinteger(vm,sprite(vm).priority); return 1; }
SQInteger blend(HSQUIRRELVM vm) {
    args(vm,1); auto mode=number(vm,2);if(mode!=floor(mode)||mode<0||mode>20)throw std::runtime_error("Invalid sprite blend mode"); CGBlendMode value;
    if(mode==0)value=kCGBlendModeCopy;
    else if(mode==1)value=kCGBlendModeNormal;
    else if(mode==2)value=kCGBlendModePlusLighter;
    else if(mode==4)value=kCGBlendModeMultiply;
    else if(mode==5)value=kCGBlendModeScreen;
    else if(mode==6)value=kCGBlendModeOverlay;
    else if(mode==7)value=kCGBlendModeColorDodge;
    else if(mode==9)value=kCGBlendModeColorBurn;
    else if(mode==11)value=kCGBlendModeSoftLight;
    else if(mode==12)value=kCGBlendModeHardLight;
    else if(mode==17)value=kCGBlendModeDarken;
    else if(mode==18)value=kCGBlendModeLighten;
    else if(mode==19)value=kCGBlendModeDifference;
    else if(mode==20)value=kCGBlendModeExclusion;
    else if(mode==3||mode==8||mode==10||(mode>=13&&mode<=16))value=kCGBlendModeNormal;
    else throw std::runtime_error("Unsupported sprite blend mode " + std::to_string(mode));
    sprite(vm).blend=value;sprite(vm).blendMode=int(mode); return 0;
}
SQInteger timeScale(HSQUIRRELVM vm) { args(vm,1); auto v=number(vm,2); if(v<0) throw std::runtime_error("Negative sprite timescale"); sprite(vm).timeScale=v; return 0; }
SQInteger actionCompatibleMode(HSQUIRRELVM vm) { args(vm,1); auto v=number(vm,2); if(v!=floor(v)||v<0||v>1) throw std::runtime_error("Invalid sprite action compatibility mode"); sprite(vm).actionCompatibleMode=v; return 0; }
SQInteger fade(HSQUIRRELVM vm) {
    args(vm,3);auto value=number(vm,2),duration=number(vm,3);auto curve=tempo(vm,4);    if(value<0||value>10||duration<0||duration>86400000)throw std::runtime_error("Invalid fade or unsupported tempo");
    auto &s=sprite(vm);s.fadeFrom=s.alpha;s.fadeTarget=value;s.fadeDuration=duration;s.fadeElapsed=0;s.fadeTempo=curve;
    if(duration==0)s.alpha=value;return 0;
}
// These action types currently accept only immediate operations, or reject their setters.
SQInteger isMoving(HSQUIRRELVM vm) {args(vm,0);auto &s=sprite(vm);sq_pushbool(vm,s.moveElapsed<s.moveDuration);return 1;}
SQInteger isScaling(HSQUIRRELVM vm) {args(vm,0);auto &s=sprite(vm);sq_pushbool(vm,s.scaleElapsed<s.scaleDuration);return 1;}
SQInteger isFading(HSQUIRRELVM vm) {args(vm,0);sq_pushbool(vm,sprite(vm).fadeElapsed<sprite(vm).fadeDuration);return 1;}
SQInteger fadeTimer(HSQUIRRELVM vm) {args(vm,0);sq_pushinteger(vm,sprite(vm).fadeElapsed);return 1;}
SQInteger setFadeTimer(HSQUIRRELVM vm) {
    args(vm,1); double value;
    // ponytail: integers validate in 64 bits first; float32 cannot represent 86400001 (rounds to the bound).
    if (sq_gettype(vm,2)==OT_INTEGER) {
        SQInteger raw; if(SQ_FAILED(sq_getinteger(vm,2,&raw))||raw<0||raw>86400000) throw std::runtime_error("Invalid fade timer");
        value=(double)raw;
    } else {
        value=number(vm,2);
        if(value<0||value>86400000) throw std::runtime_error("Invalid fade timer");
    }
    auto &s=sprite(vm); s.fadeElapsed=value;
    if(s.fadeDuration>0) s.alpha=s.fadeFrom+(s.fadeTarget-s.fadeFrom)*tempoProgress(s.fadeTempo,std::min(value,s.fadeDuration)/s.fadeDuration);
    return 0;
}
SQInteger move(HSQUIRRELVM vm) {
    args(vm,4);auto x=number(vm,2),y=number(vm,3),duration=number(vm,4);auto curve=tempo(vm,5);
    if(duration<0||duration>86400000)throw std::runtime_error("Invalid move or unsupported tempo");
    auto &s=sprite(vm);s.moveFromX=s.x;s.moveFromY=s.y;s.moveTargetX=x;s.moveTargetY=y;s.moveDuration=duration;s.moveElapsed=0;s.moveTempo=curve;
    if(duration==0){s.x=x;s.y=y;}return 0;
}
SQInteger move3D(HSQUIRRELVM vm) {
    args(vm,5);auto x=number(vm,2),y=number(vm,3),z=number(vm,4),duration=number(vm,5);auto curve=tempo(vm,6);
    if(duration<0||duration>86400000)throw std::runtime_error("Invalid move3D or unsupported tempo");
    auto &s=sprite(vm);s.spatial3D=true;s.moveFromX=s.x;s.moveFromY=s.y;s.moveFromZ=s.z;s.moveTargetX=x;s.moveTargetY=y;s.moveTargetZ=z;s.moveDuration=duration;s.moveElapsed=0;s.moveTempo=curve;
    if(duration==0){s.x=x;s.y=y;s.z=z;}return 0;
}
SQInteger scale(HSQUIRRELVM vm) {
    args(vm,4);auto x=number(vm,2),y=number(vm,3),duration=number(vm,4);auto curve=tempo(vm,5);
    if(duration<0||duration>86400000)throw std::runtime_error("Invalid scale or unsupported tempo");
    auto &s=sprite(vm);s.scaleFromX=s.scaleX;s.scaleFromY=s.scaleY;s.scaleTargetX=x;s.scaleTargetY=y;s.scaleDuration=duration;s.scaleElapsed=0;s.scaleTempo=curve;
    if(duration==0){s.scaleX=x;s.scaleY=y;}return 0;
}
SQInteger erase(HSQUIRRELVM vm) { args(vm,1); auto v=number(vm,2); if(v!=0&&v!=1) throw std::runtime_error("Invalid erase flag"); sprite(vm).erased=v; return 0; }
SQInteger transition(HSQUIRRELVM vm) {
    args(vm,6);
    for (int i = 2; i <= 4; ++i) { auto v = number(vm, i); if (!std::isfinite(v)) throw std::runtime_error("Invalid transition rate"); }
    const char *mask = nullptr;
    if (SQ_FAILED(sq_getstring(vm, 5, &mask)) || !*mask || sq_getsize(vm, 5) > 256 || strlen(mask) != (size_t)sq_getsize(vm, 5)) throw std::runtime_error("Invalid transition mask");
    auto &s = sprite(vm); auto time = number(vm, 6);
    int curve = 0;
    if (sq_gettype(vm, 7) != OT_NULL) { auto v = number(vm, 7); if (v != std::floor(v) || v < 0 || v > 60) throw std::runtime_error("Invalid transition tempo"); curve = (int)v; }
    if (time < 0 || time > 86400000) throw std::runtime_error("Invalid transition time");
    // A rule-image wipe: coverage goes from `src` to `dst`, darker rule pixels first, with `rate` as the soft edge width.
    auto unit = [](double v) { v = v > 1 ? v / 1000 : v; return v < 0 ? 0.0 : v > 1 ? 1.0 : v; };
    s.wipe.value = {{unit(number(vm, 2)), 0, 0}};
    s.wipe.set({{unit(number(vm, 3)), 0, 0}}, time, curve);
    s.wipeSoftness = unit(number(vm, 4));
    if (s.wipeFile != mask) {
        s.wipeFile = mask; s.wipeRule.clear(); s.wipeWidth = s.wipeHeight = 0;
        // ponytail: an unreadable rule image degrades to a plain cross-fade instead of stopping the scene.
        try {
            auto bytes = tn_load_resource(vm, mask); auto data = CFDataCreate(nullptr, bytes.data(), bytes.size());
            auto source = CGImageSourceCreateWithData(data, nullptr); CFRelease(data);
            auto rule = source ? CGImageSourceCreateImageAtIndex(source, 0, nullptr) : nullptr; if (source) CFRelease(source);
            if (rule) {
                size_t w = CGImageGetWidth(rule), h = CGImageGetHeight(rule);
                if (w > 0 && h > 0 && w <= 4096 && h <= 4096) {
                    s.wipeRule.assign(w * h, 0);
                    auto gray = CGColorSpaceCreateDeviceGray();
                    auto target = CGBitmapContextCreate(s.wipeRule.data(), w, h, 8, w, gray, kCGImageAlphaNone); CGColorSpaceRelease(gray);
                    if (target) { CGContextDrawImage(target, CGRectMake(0, 0, w, h), rule); CGContextRelease(target); s.wipeWidth = w; s.wipeHeight = h; }
                    else s.wipeRule.clear();
                }
                CGImageRelease(rule);
            }
        } catch (const std::exception &) { s.wipeRule.clear(); }
    }
    return 0;
}
SQInteger isTransitioning(HSQUIRRELVM vm) { args(vm,0); sq_pushbool(vm, sprite(vm).wipe.active()); return 1; }
SQInteger getTransitionTimer(HSQUIRRELVM vm) { args(vm,0); sq_pushinteger(vm,(SQInteger)sprite(vm).wipe.elapsed); return 1; }
SQInteger setTransitionTimer(HSQUIRRELVM vm) { args(vm,1); auto value=number(vm,2); if(value<0||value>86400000) throw std::runtime_error("Invalid transition timer"); sprite(vm).wipe.seek(value); return 0; }
SQInteger saveImage(HSQUIRRELVM vm) {
    args(vm,4); const char *path=nullptr;
    if(SQ_FAILED(sq_getstring(vm,2,&path)) || !*path || strlen(path)!=(size_t)sq_getsize(vm,2) || sq_getsize(vm,2)>4096) throw std::runtime_error("Invalid save image path");
    auto w=number(vm,3),h=number(vm,4),mode=number(vm,5);
    if(w!=floor(w)||h!=floor(h)||w<=0||h<=0||w>2048||h>2048) throw std::runtime_error("Invalid save image dimensions");
    if(mode!=floor(mode)||mode<0||mode>16) throw std::runtime_error("Invalid save image mode");
    auto &s=sprite(vm);
    CGImageRef src=s.image;
    CGImageRef screen=nullptr;
    if(!src) {
        auto sw=tn_screen_width(vm),sh=tn_screen_height(vm);
        screen=tn_render_sprites(vm,sw,sh); src=screen;
    }
    auto space=CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    auto context=CGBitmapContextCreate(nullptr,(size_t)w,(size_t)h,8,0,space,kCGImageAlphaPremultipliedLast); CGColorSpaceRelease(space);
    if(!context) { if(screen)CGImageRelease(screen); throw std::runtime_error("Cannot allocate save image target"); }
    CGContextDrawImage(context,CGRectMake(0,0,w,h),src);
    auto frame=CGBitmapContextCreateImage(context); CGContextRelease(context);
    if(screen)CGImageRelease(screen);
    if(!frame) throw std::runtime_error("Cannot render save image");
    auto png=CFDataCreateMutable(nullptr,0);
    auto dest=CGImageDestinationCreateWithData(png,CFSTR("public.png"),1,nullptr);
    if(!dest) { CGImageRelease(frame); CFRelease(png); throw std::runtime_error("Cannot encode save image"); }
    CGImageDestinationAddImage(dest,frame,nullptr); CGImageRelease(frame);
    if(!CGImageDestinationFinalize(dest)) { CFRelease(dest); CFRelease(png); throw std::runtime_error("Cannot encode save image"); }
    CFRelease(dest);
    auto bytes=CFDataGetBytePtr(png); auto count=CFDataGetLength(png);
    if(count<=0||count>64*1024*1024) { CFRelease(png); throw std::runtime_error("Invalid save image size"); }
    // ponytail: PNG bytes under our save root; loading the thumbnail view is still pending.
    int fd=-1;
    try { fd=tn_open_save_write(vm,path); }
    catch(...) { CFRelease(png); throw; }
    size_t written=0;
    while(written<(size_t)count) {
        auto n=::write(fd,bytes+written,count-written);
        if(n<0&&errno==EINTR)continue;
        if(n<=0){::close(fd);CFRelease(png);throw std::runtime_error("Save image write failed");}
        written+=n;
    }
    ::close(fd); CFRelease(png); return 0;
}
SQInteger stop(HSQUIRRELVM vm) { args(vm,0); sprite(vm).captureActive=false;return 0; }
const char *stringArg(HSQUIRRELVM vm, int index) {
    const char *value = nullptr;
    if (SQ_FAILED(sq_getstring(vm,index,&value)) || strlen(value) != (size_t)sq_getsize(vm,index)) throw std::runtime_error("Expected string without NUL");
    return value;
}
SQInteger rtConstruct(HSQUIRRELVM vm) {
    args(vm,1); const char *name = nullptr;
    if (SQ_FAILED(sq_getstring(vm,2,&name)) || !*name || sq_getsize(vm,2)>256 || strlen(name)!=(size_t)sq_getsize(vm,2)) throw std::runtime_error("Invalid render target name");
    SQUserPointer p = nullptr;
    if (SQ_FAILED(sq_getinstanceup(vm,1,&p,&renderTargetTag)) || p) throw std::runtime_error("Render target already initialized");
    auto &registry = tn_sprites(vm);
    if (registry.size() >= 4096) throw std::runtime_error("Sprite limit reached");
    auto s = new Sprite; s->registry = &registry; s->name = name; s->target = true; registry.push_back(s);
    sq_setinstanceup(vm,1,s); sq_setreleasehook(vm,1,release); return 0;
}
SQInteger rtCreate(HSQUIRRELVM vm) {
    args(vm,3);
    auto w = number(vm,2), h = number(vm,3), flag = number(vm,4);
    dimensions(w, h);
    if (w != floor(w) || h != floor(h)) throw std::runtime_error("Invalid render target dimensions");
    if (flag != 0 && flag != 1) throw std::runtime_error("Invalid render target flag");
    auto &s = sprite(vm);
    if (s.image) { CGImageRelease(s.image); s.image = nullptr; }
    s.width = w; s.height = h; s.capture = flag == 1;
    sq_pushinteger(vm,0); return 1;
}
SQInteger rtDelay(HSQUIRRELVM vm) {
    args(vm,1); auto value = number(vm,2);
    if (value != 0 && value != 1) throw std::runtime_error("Invalid delay rendering flag");
    sprite(vm).delayRendering = (value == 1); return 0;
}
SQInteger rtEffect(HSQUIRRELVM vm) {
    args(vm,2);std::string path=stringArg(vm,2);auto flag=number(vm,3);auto slash=path.find_last_of('/');std::string name=path.substr(slash==std::string::npos?0:slash+1);if(name.size()>4&&name.substr(name.size()-4)==".cso")name.resize(name.size()-4);
    const std::vector<std::string> supported={"pssimple","pssimplealphablend","psnegaposi","psmonochrome","pssepia","pshsv","pscolorlevel","psripple","psraster","pslens","psradialblur","psdirectionalblur","psgaussianblur_x","psgaussianblur_y","psgaussianblur_xy","psgaussianfilter","psbloom"};
    if(std::find(supported.begin(),supported.end(),name)==supported.end()||flag!=floor(flag)||flag<0||flag>16)throw std::runtime_error("Unsupported custom pixel shader: "+path);
    auto &s=sprite(vm);s.customShader=name;s.customParameters.clear();return 0;
}
SQInteger rtEffectParam(HSQUIRRELVM vm) {
    args(vm,1);auto &s=sprite(vm);std::vector<double> values;
    if(sq_gettype(vm,2)==OT_ARRAY){auto count=sq_getsize(vm,2);if(count>32)throw std::runtime_error("Too many shader constants");for(SQInteger i=0;i<count;++i){sq_pushinteger(vm,i);if(SQ_FAILED(sq_get(vm,2)))throw std::runtime_error("Missing shader constant");auto n=number(vm,-1);sq_pop(vm,1);if(std::abs(n)>1e9)throw std::runtime_error("Invalid shader constant");values.push_back(n);}}
    else {auto n=number(vm,2);if(std::abs(n)>1e9)throw std::runtime_error("Invalid shader constant");values.push_back(n);}
    s.customParameters=std::move(values);return 0;
}
SQInteger setSurface(HSQUIRRELVM vm) {
    args(vm,1); auto name = std::string(stringArg(vm,2));
    if (name.size() > 4096) throw std::runtime_error("Invalid surface name");
    sprite(vm).surface = name;
    return 0;
}
void bezierSample(Sprite &s) {
    if (s.bezier.empty() || s.bezDuration <= 0) return;
    double t = tempoProgress(s.bezTempo, std::min(1.0, s.bezElapsed / s.bezDuration));
    double seg = t * (s.bezier.size() - 1);
    size_t i = std::min(s.bezier.size() - 1, (size_t)seg);
    if (i + 1 >= s.bezier.size()) { s.x = s.bezier.back().x; s.y = s.bezier.back().y;s.z=s.bezier.back().z; return; }
    double f = seg - i;
    s.x = s.bezier[i].x + (s.bezier[i + 1].x - s.bezier[i].x) * f;
    s.y = s.bezier[i].y + (s.bezier[i + 1].y - s.bezier[i].y) * f;
    s.z=s.bezier[i].z+(s.bezier[i+1].z-s.bezier[i].z)*f;
}
SQInteger setBezier(HSQUIRRELVM vm) {
    if (sq_gettop(vm) != 3 && sq_gettop(vm) != 4) throw std::runtime_error("SQSprite.setBezier expects x, y and an optional z");
    auto x = number(vm, 2), y = number(vm, 3);
    double z=sq_gettop(vm)==4?number(vm,4):sprite(vm).z;
    auto &s = sprite(vm);
    if (s.bezier.size() >= 1024) throw std::runtime_error("Bezier point limit reached");
    s.bezier.push_back({x,y,z});if(sq_gettop(vm)==4)s.spatial3D=true;return 0;
}
SQInteger beginBezier(HSQUIRRELVM vm) {
    args(vm, 2);
    auto duration = number(vm, 2);
    if (duration < 0 || duration > 86400000) throw std::runtime_error("Invalid bezier duration");
    auto &s = sprite(vm); auto curve = tempo(vm, 3);
    s.bezDuration = duration; s.bezElapsed = 0; s.bezTempo = curve;
    if (duration == 0 && !s.bezier.empty()) { s.x = s.bezier.back().x; s.y = s.bezier.back().y;s.z=s.bezier.back().z; }
    bezierSample(s); return 0;
}
SQInteger resetBezier(HSQUIRRELVM vm) {
    args(vm, 0); auto &s = sprite(vm);
    s.bezier.clear(); s.bezDuration = 0; s.bezElapsed = 0; return 0;
}
SQInteger getBezierTimer(HSQUIRRELVM vm) { args(vm, 0); sq_pushinteger(vm, (SQInteger)sprite(vm).bezElapsed); return 1; }
SQInteger setBezierTimer(HSQUIRRELVM vm) {
    args(vm, 1); auto value = number(vm, 2);
    if (value < 0 || value > 86400000) throw std::runtime_error("Invalid bezier timer");
    auto &s = sprite(vm); s.bezElapsed = std::min(value, s.bezDuration); bezierSample(s); return 0;
}
SQInteger createMovie(HSQUIRRELVM vm) {
    args(vm,2);
    const char *path = nullptr;
    if (SQ_FAILED(sq_getstring(vm,2,&path)) || strlen(path) != (size_t)sq_getsize(vm,2)) throw std::runtime_error("Invalid movie path");
    auto loop = number(vm,3);
    if (loop != floor(loop) || loop < -2147483648.0 || loop > 2147483647.0) throw std::runtime_error("Invalid movie loop flag");
    // Same rules as GamePath.normalize: backslashes are separators and no segment may be empty, "." or "..".
    std::string normalized(path); for (auto &c : normalized) if (c == '\\') c = '/';
    bool safe = !normalized.empty() && normalized[0] != '/' && normalized.find(':') == std::string::npos;
    for (size_t start = 0; safe && start <= normalized.size();) {
        auto end = normalized.find('/', start); if (end == std::string::npos) end = normalized.size();
        auto part = normalized.substr(start, end - start); if (part.empty() || part == "." || part == "..") safe = false;
        start = end + 1;
    }
    if (!safe) throw std::runtime_error(std::string("Invalid virtual path: ") + path);
    auto &st = sprite(vm);
    if (st.image) { CGImageRelease(st.image); st.image = nullptr; }
    if (st.movie) { tn_movie_close(st.movie); st.movie = nullptr; }
    st.width = 0; st.height = 0; st.movieLoop = loop != 0;
    // The game's WMV3/VC-1 streams are played from the host's converted copies, named after the resource.
    // Without one (no converter installed) the movie has no picture and completes at once, so scenes still advance.
    std::string name = normalized.substr(normalized.find_last_of('/') == std::string::npos ? 0 : normalized.find_last_of('/') + 1);
    auto dot = name.find_last_of('.'); if (dot != std::string::npos) name = name.substr(0, dot);
    for (auto &c : name) c = (char)tolower((unsigned char)c);
    const auto &root = tn_movie_root(vm);
    if (!root.empty() && !name.empty()) {
        double w = 0, h = 0, seconds = 0;
        st.movie = tn_movie_open((root + "/" + name + ".mp4").c_str(), (root + "/" + name + ".m4a").c_str(), &w, &h, &seconds);
        if (st.movie) {
            st.width = w; st.height = h; tn_movie_set_volume(st.movie, std::min(1.0, st.movieVolume > 1 ? st.movieVolume / 1000 : st.movieVolume));
            if (auto frame = tn_movie_advance(st.movie, 0)) st.image = frame;
        }
    }
    // The original WMV is only needed to convert it; an iPad that received just the converted Movies folder has no dx.npk.
    // Without a converted copy the resource must still exist, so a wrong path keeps failing loudly.
    if (!st.movie) (void)tn_load_resource(vm,path);
    sq_pushinteger(vm,0); return 1;
}
SQInteger moviePlay(HSQUIRRELVM vm) {
    // Capture targets start grabbing the screen with a bare play().
    if (sq_gettop(vm) == 1) { sprite(vm).captureActive = true; return 0; }
    args(vm,1); auto loop = number(vm,2);
    if (loop != floor(loop) || loop < -2147483648.0 || loop > 2147483647.0) throw std::runtime_error("Invalid movie loop flag");
    auto &s = sprite(vm); s.movieLoop = loop != 0;
    if (s.movie) tn_movie_play(s.movie, s.movieLoop);
    return 0;
}
SQInteger moviePause(HSQUIRRELVM vm) { args(vm,0); auto &s = sprite(vm); s.captureActive = false; if (s.movie) tn_movie_pause(s.movie); return 0; }
SQInteger movieHalt(HSQUIRRELVM vm) { args(vm,0); auto &s = sprite(vm); s.captureActive = false; if (s.movie) tn_movie_stop(s.movie); return 0; }
SQInteger movieResume(HSQUIRRELVM vm) { args(vm,0); auto &s = sprite(vm); if (s.movie && tn_movie_paused(s.movie)) tn_movie_play(s.movie, s.movieLoop); return 0; }
SQInteger movieSeekTo(HSQUIRRELVM vm) { args(vm,1); auto value = number(vm,2); auto &s = sprite(vm); if (s.movie) tn_movie_seek(s.movie, value / 1000); return 0; }
template<int mode> SQInteger movieTime(HSQUIRRELVM vm) {
    args(vm,0); auto &s = sprite(vm);
    double total = s.movie ? tn_movie_duration(s.movie) : 0, at = s.movie ? tn_movie_time(s.movie) : 0;
    sq_pushinteger(vm, (SQInteger)((mode == 0 ? total : total - at) * 1000)); return 1;
}
SQInteger moviePaused(HSQUIRRELVM vm) { args(vm,0); auto &s = sprite(vm); sq_pushbool(vm, s.movie && tn_movie_paused(s.movie)); return 1; }
SQInteger movieLoop(HSQUIRRELVM vm) {
    args(vm,1); auto value = number(vm,2);
    if (value != floor(value) || value < -2147483648.0 || value > 2147483647.0) throw std::runtime_error("Invalid movie loop flag");
    auto &s = sprite(vm); s.movieLoop = value != 0;
    if (s.movie) tn_movie_set_loop(s.movie, s.movieLoop);
    return 0;
}
SQInteger movieVolume(HSQUIRRELVM vm) {
    args(vm,3);
    auto value = number(vm,2), duration = number(vm,3);
    if (!std::isfinite(value) || value < 0 || value > 1000 || duration < 0 || duration > 86400000) throw std::runtime_error("Invalid movie volume");
    auto curve = tempo(vm,4);
    (void)curve; auto &s = sprite(vm); s.movieVolume = value;
    // ponytail: the fade time is not ramped; movie volume changes apply at once. Script volumes run 0...1000.
    if (s.movie) tn_movie_set_volume(s.movie, std::min(1.0, value > 1 ? value / 1000 : value));
    return 0;
}
SQInteger maskConstruct(HSQUIRRELVM vm) {
    args(vm,1); const char *name = nullptr;
    if (SQ_FAILED(sq_getstring(vm,2,&name)) || !*name || sq_getsize(vm,2)>256 || strlen(name)!=(size_t)sq_getsize(vm,2)) throw std::runtime_error("Invalid mask name");
    SQUserPointer p = nullptr;
    if (SQ_FAILED(sq_getinstanceup(vm,1,&p,&maskTag)) || p) throw std::runtime_error("Mask already initialized");
    auto &registry = tn_sprites(vm);
    if (registry.size() >= 4096) throw std::runtime_error("Sprite limit reached");
    auto s = new Sprite; s->registry = &registry; s->name = name; s->mask = true; registry.push_back(s);
    sq_setinstanceup(vm,1,s); sq_setreleasehook(vm,1,release); return 0;
}
SQInteger setDiffuseOnly(HSQUIRRELVM vm) {
    args(vm,1); auto value = number(vm,2);
    if (value != 0 && value != 1) throw std::runtime_error("Invalid diffuse-only flag");
    sprite(vm).diffuseOnly = (value == 1); return 0;
}
SQInteger setMask(HSQUIRRELVM vm) {
    args(vm,1); auto name = std::string(stringArg(vm,2));
    if (name.size() > 4096) throw std::runtime_error("Invalid mask name");
    // The script passes the literal "null" to take a mask off.
    sprite(vm).maskName = name == "null" ? std::string() : name;
    return 0;
}
SQInteger effectMethod(HSQUIRRELVM vm) {
    const char *method=nullptr; if(SQ_FAILED(sq_getstring(vm,-1,&method)))throw std::runtime_error("Missing effect method");
    std::string name=method; sq_pop(vm,1); return tn_effect_method(vm,sprite(vm).effects,name.c_str());
}
SQInteger motionBlur(HSQUIRRELVM vm) {
    args(vm,5);auto on=number(vm,2),count=number(vm,3),alpha=number(vm,4),latency=duration(vm,5),back=number(vm,6);
    if((on!=0&&on!=1)||count!=floor(count)||count<0||count>64||alpha<0||alpha>1||(back!=0&&back!=1))throw std::runtime_error("Invalid motion blur settings");
    auto &s=sprite(vm);s.trailMax=on?int(count):0;s.trailAlpha=alpha;s.trailLatency=latency;s.trailBehind=back!=0;
    for(auto &t:s.trails)CGImageRelease(t.image);s.trails.clear();return 0;
}

double power(HSQUIRRELVM vm, int n) { auto value = number(vm, n); return value < 0 ? 0 : value > 1 ? 1 : value; }
template<Track Sprite::*track> SQInteger setEffectPower(HSQUIRRELVM vm) {
    args(vm,3); auto value = power(vm,2); auto time = duration(vm,3); auto curve = tempo(vm,4);
    (sprite(vm).*track).set({{value,0,0}}, time, curve); return 0;
}
template<Track Sprite::*track> SQInteger getEffectPower(HSQUIRRELVM vm) { args(vm,0); sq_pushfloat(vm,(sprite(vm).*track).value[0]); return 1; }
SQInteger setMonochromePower(HSQUIRRELVM vm) {
    args(vm,5); auto value = power(vm,2), cb = number(vm,3), cr = number(vm,4); auto time = duration(vm,5); auto curve = tempo(vm,6);
    auto &s = sprite(vm); s.monoCb = cb; s.monoCr = cr; s.mono.set({{value,0,0}}, time, curve); return 0;
}
SQInteger setShadingParameter(HSQUIRRELVM vm) {
    args(vm,2); auto level = number(vm,2), density = number(vm,3);
    if (level < 0 || level > 16 || density < 0) throw std::runtime_error("Invalid shading parameter");
    auto &s = sprite(vm); s.shadeLevel = level; s.shadeDensity = density; return 0;
}
template<double Sprite::*member> SQInteger getEffectValue(HSQUIRRELVM vm) { args(vm,0); sq_pushfloat(vm,sprite(vm).*member); return 1; }
void effectResults(HSQUIRRELVM vm,std::initializer_list<double> values){sq_pushroottable(vm);int index=1;for(auto v:values){auto name="SQMATH_RET_"+std::to_string(index++);sq_pushstring(vm,name.c_str(),-1);sq_pushfloat(vm,v);sq_newslot(vm,-3,SQFalse);}sq_pop(vm,1);}
void vecXY(HSQUIRRELVM vm, int index, double &x, double &y) {
    auto kind = sq_gettype(vm, index);
    if (kind != OT_INSTANCE && kind != OT_TABLE) throw std::runtime_error("Expected shake vector");
    sq_pushstring(vm, "x", -1); sq_get(vm, index < 0 ? index - 1 : index);
    sq_pushstring(vm, "y", -1); sq_get(vm, index < 0 ? index - 1 : index);
    SQFloat vx, vy;
    if (SQ_FAILED(sq_getfloat(vm, -2, &vx)) || SQ_FAILED(sq_getfloat(vm, -1, &vy)) || !std::isfinite(vx) || !std::isfinite(vy)) { sq_pop(vm, 2); throw std::runtime_error("Invalid shake vector components"); }
    sq_pop(vm, 2); x = vx; y = vy;
}
// Shake: the sprite jumps to a new offset every `frequency` milliseconds while the amplitude goes from `start` to `end`.
template<bool random> SQInteger shakeStart(HSQUIRRELVM vm) {
    if (sq_gettop(vm) != 8) throw std::runtime_error("Sprite shake expects two vectors and five integers");
    double x0, y0, x1, y1;
    vecXY(vm, 2, x0, y0); vecXY(vm, 3, x1, y1);
    SQInteger values[5];
    for (int i = 4; i <= 8; ++i)
        if (sq_gettype(vm, i) != OT_INTEGER || SQ_FAILED(sq_getinteger(vm, i, &values[i - 4]))) throw std::runtime_error("Invalid shake parameter");
    if (values[0]<1||values[1]<0||values[1]>60||values[4]<0||values[4]>60||values[2] < 0 || values[2] > 86400000 || values[3] < 0 || values[3] > 60) throw std::runtime_error("Invalid shake time or tempo");
    auto &s = sprite(vm);
    s.shakeFrom[0] = x0; s.shakeFrom[1] = y0; s.shakeTo[0] = x1; s.shakeTo[1] = y1;
    s.shakePeriod = std::max<double>(1, (double)values[0]); s.shakeDuration = (double)values[2]; s.shakeElapsed = 0; s.shakeTempo = (int)values[3];
    s.shakeInterpolation=int(values[1]);s.shakeBeatTempo=int(values[4]);s.shakeRandom = random; s.shakeBeat = -1; s.shakeX = s.shakeY = 0;
    return 0;
}
void shakeSample(Sprite &s) {
    if (s.shakeElapsed >= s.shakeDuration) { s.shakeX = s.shakeY = 0; return; }
    long beat = (long)(s.shakeElapsed / s.shakePeriod);
    if (beat == s.shakeBeat&&!s.shakeInterpolation) return;
    s.shakeBeat = beat;
    double p = tempoProgress(s.shakeTempo, s.shakeElapsed / s.shakeDuration);
    double ax = s.shakeFrom[0] + (s.shakeTo[0] - s.shakeFrom[0]) * p, ay = s.shakeFrom[1] + (s.shakeTo[1] - s.shakeFrom[1]) * p;
    s.shakeX=tn_shake_axis(s.shakeElapsed,s.shakePeriod,ax,s.shakeRandom,s.shakeInterpolation,s.shakeBeatTempo,0,s.shakeSeed);
    s.shakeY=tn_shake_axis(s.shakeElapsed,s.shakePeriod,ay,s.shakeRandom,s.shakeInterpolation,s.shakeBeatTempo,1,s.shakeSeed);
}
SQInteger isShaking(HSQUIRRELVM vm) { args(vm,0); auto &s = sprite(vm); sq_pushbool(vm, s.shakeElapsed < s.shakeDuration); return 1; }
SQInteger getShakeTimer(HSQUIRRELVM vm) { args(vm,0); sq_pushinteger(vm, (SQInteger)sprite(vm).shakeElapsed); return 1; }
SQInteger setShakeTimer(HSQUIRRELVM vm) {
    args(vm,1); auto value = number(vm,2); if (value < 0 || value > 86400000) throw std::runtime_error("Invalid shake timer");
    auto &s = sprite(vm); s.shakeElapsed = std::min(value, s.shakeDuration); s.shakeBeat = -1; shakeSample(s); return 0;
}
SQInteger rtCopyTarget(HSQUIRRELVM vm) {
    args(vm,1); sprite(vm).copyTarget = stringArg(vm,2);
    return 0;
}
SQInteger rtClear(HSQUIRRELVM vm) { args(vm,0); auto &s=sprite(vm); if(s.image){CGImageRelease(s.image);s.image=nullptr;} return 0; }
SQInteger setFiltering(HSQUIRRELVM vm) {
    args(vm,1); auto value = number(vm,2);
    if (value != 0 && value != 1) throw std::runtime_error("Invalid texture filtering flag");
    sprite(vm).filtering = (value == 1); return 0;
}
// A sprite's own placement: its position, then scale and turn around the pivot (the middle of the sprite, moved by
// setPivot, the scripts' SetVertex). Turns around x and y have no depth here, so they only foreshorten.
CGAffineTransform placement(const Sprite &s, bool shaken) {
    double pivotX = s.width / 2 + s.pivotX, pivotY = s.height / 2 + s.pivotY;
    auto t = CGAffineTransformMakeTranslation(s.x + (shaken ? s.shakeX : 0) + pivotX, s.y + (shaken ? s.shakeY : 0) + pivotY);
    t = CGAffineTransformScale(t, s.scaleX, s.scaleY); t = CGAffineTransformTranslate(t, -pivotX, -pivotY);
    auto &turn = s.rotation.value;
    if (turn[0] != 0 || turn[1] != 0 || turn[2] != 0) {
        double cx = s.hasCenter ? s.centerX : pivotX, cy = s.hasCenter ? s.centerY : pivotY, radians = M_PI / 180;
        t = CGAffineTransformTranslate(t, cx, cy); t = CGAffineTransformRotate(t, turn[2] * radians);
        t = CGAffineTransformScale(t, std::cos(turn[1] * radians), std::cos(turn[0] * radians)); t = CGAffineTransformTranslate(t, -cx, -cy);
    }
    return t;
}
// Sprite space to canvas space. A linked sprite lives in its parent's space, so moving, scaling or turning the parent
// carries it along; the scripts build their camera (zoom and pan nodes) out of such chains.
CGAffineTransform worldTransform(HSQUIRRELVM vm, const Sprite &s) {
    auto t = placement(s, true); auto node = &s;
    for (int depth = 0; depth < 16 && !node->linkParent.empty(); ++depth) {
        const Sprite *parent = nullptr;
        for (auto pointer : tn_sprites(vm)) { auto other = static_cast<Sprite *>(pointer); if (other != node && other->name == node->linkParent) { parent = other; break; } }
        if (!parent || parent == &s) break;
        t = CGAffineTransformConcat(t, placement(*parent, true)); node = parent;
    }
    return t;
}
std::array<double,3> rotatePoint(std::array<double,3> p,const std::array<double,3> &angles){
    for(int axis=0;axis<3;++axis){int a=(axis+1)%3,b=(axis+2)%3;double angle=angles[axis]*M_PI/180,c=std::cos(angle),s=std::sin(angle),x=p[a],y=p[b];p[a]=x*c-y*s;p[b]=x*s+y*c;}return p;
}
std::array<double,3> worldPoint(HSQUIRRELVM vm,const Sprite &s,double x,double y,double z){
    std::array<double,3> p{{x,y,z}};const Sprite *node=&s;std::vector<const Sprite *> seen;
    while(node&&seen.size()<16&&std::find(seen.begin(),seen.end(),node)==seen.end()){
        seen.push_back(node);double px=node->hasCenter?node->centerX:node->width/2+node->pivotX,py=node->hasCenter?node->centerY:node->height/2+node->pivotY;
        p[0]=(p[0]-px)*node->scaleX;p[1]=(p[1]-py)*node->scaleY;p=rotatePoint(p,node->rotation.value);p[0]+=px+node->x+node->shakeX;p[1]+=py+node->y+node->shakeY;p[2]+=node->z;
        const Sprite *parent=nullptr;for(auto ptr:tn_sprites(vm)){auto candidate=static_cast<Sprite *>(ptr);if(!node->linkParent.empty()&&candidate->name==node->linkParent){parent=candidate;break;}}node=parent;
    }return p;
}
SQInteger setPivot(HSQUIRRELVM vm) { args(vm,2); auto &s=sprite(vm); s.pivotX=number(vm,2); s.pivotY=number(vm,3); return 0; }
SQInteger setCamera(HSQUIRRELVM vm) {
    args(vm,3);
    auto &s=sprite(vm);
    if (sq_gettype(vm,2)==OT_NULL) {
        auto depth=number(vm,3), fov=number(vm,4);
        s.hasCamera=false;s.spatial3D=false; s.camera.clear(); s.cameraDepth=depth; s.cameraFov=fov;
        return 0;
    }
    const char *name=nullptr;
    if (SQ_FAILED(sq_getstring(vm,2,&name)) || !*name || sq_getsize(vm,2)>256 || strlen(name)!=(size_t)sq_getsize(vm,2)) throw std::runtime_error("Invalid camera name");
    auto depth=number(vm,3), fov=number(vm,4);
    s.camera=name; s.cameraDepth=depth; s.cameraFov=fov; s.hasCamera=true;
    return 0;
}
SQInteger linkSprite(HSQUIRRELVM vm) {
    args(vm,1); const char *name = nullptr;
    if (SQ_FAILED(sq_getstring(vm,2,&name)) || !*name || sq_getsize(vm,2)>256 || strlen(name)!=(size_t)sq_getsize(vm,2)) throw std::runtime_error("Invalid link name");
    sprite(vm).linkParent = name; return 0;
}
std::array<double,3> vec3(HSQUIRRELVM vm, int n) { return {{number(vm,n), number(vm,n+1), number(vm,n+2)}}; }
SQInteger rotate(HSQUIRRELVM vm) { args(vm,5); auto to=vec3(vm,2); auto time=duration(vm,5); sprite(vm).rotation.set(to,time,tempo(vm,6)); return 0; }
SQInteger getRotate(HSQUIRRELVM vm) { args(vm,0); auto &v=sprite(vm).rotation.value; effectResults(vm,{v[0],v[1],v[2]}); return 0; }
SQInteger isRotating(HSQUIRRELVM vm) { args(vm,0); sq_pushbool(vm,sprite(vm).rotation.active()); return 1; }
SQInteger getUVOffset(HSQUIRRELVM vm){args(vm,0);auto &s=sprite(vm);sq_newarray(vm,0);for(int i=0;i<2;++i){sq_pushfloat(vm,s.scroll.value[i]/std::max(1.0,i?s.height:s.width));sq_arrayappend(vm,-2);}return 1;}
SQInteger setUVOffset(HSQUIRRELVM vm){args(vm,2);auto &s=sprite(vm);s.scroll.set({{number(vm,2)*s.width,number(vm,3)*s.height,0}},0,0);return 0;}
SQInteger transitionFile(HSQUIRRELVM vm){args(vm,0);auto &s=sprite(vm);sq_pushstring(vm,s.wipeFile.c_str(),SQInteger(s.wipeFile.size()));return 1;}
SQInteger scrollTo(HSQUIRRELVM vm) { args(vm,4); std::array<double,3> to {{number(vm,2),number(vm,3),0}}; auto time=duration(vm,4); sprite(vm).scroll.set(to,time,tempo(vm,5)); return 0; }
SQInteger getScroll(HSQUIRRELVM vm) { args(vm,0); auto &v=sprite(vm).scroll.value; effectResults(vm,{v[0],v[1]}); return 0; }
int vertexIndex(HSQUIRRELVM vm, int n, int lowest) {
    auto index=number(vm,n);
    if(index!=floor(index)||index<lowest||index>3) throw std::runtime_error("Invalid sprite vertex");
    return (int)index;
}
SQInteger moveVertex(HSQUIRRELVM vm) {
    args(vm,5); auto index=vertexIndex(vm,2,-1); std::array<double,3> to {{number(vm,3),number(vm,4),0}}; auto time=duration(vm,5); auto curve=tempo(vm,6);
    auto &s=sprite(vm);
    for(int vertex=0;vertex<4;++vertex) if(index<0||index==vertex) s.vertexMoves[vertex].set(to,time,curve);
    return 0;
}
SQInteger getVertexMove(HSQUIRRELVM vm) { args(vm,1); auto &v=sprite(vm).vertexMoves[vertexIndex(vm,2,0)].value; effectResults(vm,{v[0],v[1]}); return 0; }
template<Track Sprite::*track> SQInteger getTrackTimer(HSQUIRRELVM vm) { args(vm,0); sq_pushinteger(vm,(SQInteger)(sprite(vm).*track).elapsed); return 1; }
template<Track Sprite::*track> SQInteger setTrackTimer(HSQUIRRELVM vm) { args(vm,1); (sprite(vm).*track).seek(duration(vm,2)); return 0; }
// Vertex and colour timers are per vertex; index -1 addresses all four (and reads the first).
SQInteger getVertexTimer(HSQUIRRELVM vm) { args(vm,1); auto index=vertexIndex(vm,2,-1); sq_pushinteger(vm,(SQInteger)sprite(vm).vertexMoves[std::max(index,0)].elapsed); return 1; }
SQInteger setVertexTimer(HSQUIRRELVM vm) {
    args(vm,2); auto index=vertexIndex(vm,2,-1); auto value=duration(vm,3); auto &s=sprite(vm);
    for(int vertex=0;vertex<4;++vertex) if(index<0||index==vertex) s.vertexMoves[vertex].seek(value);
    return 0;
}
SQInteger getColorTimer(HSQUIRRELVM vm) { args(vm,1); auto index=vertexIndex(vm,2,-1); sq_pushinteger(vm,(SQInteger)sprite(vm).colorTracks[std::max(index,0)].elapsed); return 1; }
SQInteger setColorTimer(HSQUIRRELVM vm) {
    args(vm,2); auto index=vertexIndex(vm,2,-1); auto value=duration(vm,3); auto &s=sprite(vm);
    for(int vertex=0;vertex<4;++vertex) if(index<0||index==vertex) { s.colorTracks[vertex].seek(value); if(s.colorTracks[vertex].duration>0) s.colors[vertex]=s.colorTracks[vertex].value; }
    return 0;
}
SQInteger setCenter(HSQUIRRELVM vm) { args(vm,2); auto &s=sprite(vm); s.centerX=number(vm,2); s.centerY=number(vm,3); s.hasCenter=true; return 0; }
SQInteger setClickable(HSQUIRRELVM vm) { args(vm,2); auto &s=sprite(vm); s.clickable=(int)number(vm,2); s.clickableMode=(int)number(vm,3); return 0; }
SQInteger setChangeCursor(HSQUIRRELVM vm) { args(vm,1); sprite(vm).changeCursor=(int)number(vm,2); return 0; }
SQInteger splitFace(HSQUIRRELVM vm) {
    args(vm,5);auto rows=number(vm,2),columns=number(vm,3),link=number(vm,4),seed=number(vm,5),regular=number(vm,6);
    if(rows<1||columns<1||rows!=floor(rows)||columns!=floor(columns)||rows*columns>4096||link<0||link>1||(regular!=0&&regular!=1))throw std::runtime_error("Invalid split mesh");
    auto &s=sprite(vm);s.splitRows=int(rows);s.splitColumns=int(columns);s.splitLink=link;s.splitSeed=uint32_t(seed);s.splitRegular=regular!=0;return 0;
}
SQInteger clearSplitAction(HSQUIRRELVM vm) { args(vm,0);auto &s=sprite(vm);s.splitActions.clear();s.splitProgress=TNTrack();return 0; }
void splitFields(HSQUIRRELVM vm,int index,const std::string &prefix,Sprite::SplitAction &action,int depth=0) {
    if(depth>4||action.values.size()>256)throw std::runtime_error("Split action limit exceeded");
    index=index<0?int(sq_gettop(vm))+index+1:index;if(sq_gettype(vm,index)!=OT_TABLE)throw std::runtime_error("Split action expects a table");
    sq_pushnull(vm);while(SQ_SUCCEEDED(sq_next(vm,index))){const char *key=nullptr;if(SQ_FAILED(sq_getstring(vm,-2,&key))||strlen(key)>64){sq_pop(vm,3);throw std::runtime_error("Invalid split field");}auto path=prefix+key;auto type=sq_gettype(vm,-1);
        if(type==OT_TABLE)splitFields(vm,-1,path+".",action,depth+1);
        else if(type==OT_BOOL){SQBool value;sq_getbool(vm,-1,&value);action.values.push_back({path,double(value)});}
        else if(type==OT_INTEGER||type==OT_FLOAT){auto value=number(vm,-1);if(std::abs(value)>1e9)throw std::runtime_error("Split field out of range");action.values.push_back({path,value});}
        else if(type!=OT_NULL)throw std::runtime_error("Invalid split action value");sq_pop(vm,2);
    }sq_pop(vm,1);
}
SQInteger pushSplitAction(HSQUIRRELVM vm) { args(vm,1);auto &s=sprite(vm);if(s.splitActions.size()>=64)throw std::runtime_error("Split action limit reached");Sprite::SplitAction action;splitFields(vm,2,"",action);s.splitActions.push_back(std::move(action));return 0; }
SQInteger beginSplitAction(HSQUIRRELVM vm) {
    args(vm,5);auto start=number(vm,2),end=number(vm,3),ms=duration(vm,4);int curve=tempo(vm,5);auto continued=sq_gettype(vm,6)==OT_NULL?0:number(vm,6);
    if(continued!=0&&continued!=1)throw std::runtime_error("Invalid split continuation flag");auto &s=sprite(vm);if(!continued)s.splitProgress.value={{start,0,0}};s.splitProgress.set({{end,0,0}},ms,curve);return 0;
}
SQInteger getSplitTimer(HSQUIRRELVM vm){args(vm,0);sq_pushinteger(vm,sprite(vm).splitProgress.elapsed);return 1;}
SQInteger setSplitTimer(HSQUIRRELVM vm){args(vm,1);sprite(vm).splitProgress.seek(duration(vm,2));return 0;}
// The spline shares the path follower used by the bezier action; a sprite runs one path at a time.
SQInteger setSpline(HSQUIRRELVM vm) {
    args(vm,5); auto x=number(vm,2),y=number(vm,3),z=number(vm,4); number(vm,5); number(vm,6);
    auto &s=sprite(vm);
    if(s.bezier.size()>=1024) throw std::runtime_error("Spline point limit reached");
    s.bezier.push_back({x,y,z});s.spatial3D=true; return 0;
}
// Movie sprites: the soundtrack is not decoded yet, so volume and position are stored and reported back.
SQInteger addSoundGroup(HSQUIRRELVM vm) { args(vm,3); stringArg(vm,2); number(vm,3); number(vm,4); sprite(vm); return 0; }
SQInteger setVolumeControlFadeTime(HSQUIRRELVM vm) { args(vm,4); for(int i=2;i<=5;++i) if(sq_gettype(vm,i)!=OT_NULL) number(vm,i); sprite(vm); return 0; }
SQInteger getMovieVolume(HSQUIRRELVM vm) { args(vm,0); sq_pushfloat(vm,sprite(vm).movieVolume); return 1; }
bool hovered(HSQUIRRELVM vm, Sprite &s) {
    if (s.erased) return false;
    if (s.width <= 0 || s.height <= 0) return false;
    // The pointer is brought into the sprite's own space, so scaled, turned and linked sprites hit where they are drawn.
    auto world = worldTransform(vm, s);
    if (std::fabs(world.a * world.d - world.b * world.c) < 1e-9) return false;
    auto point = CGPointApplyAffineTransform(CGPointMake(tn_mouse_x(vm), tn_mouse_y(vm)), CGAffineTransformInvert(world));
    return point.x >= 0 && point.x < s.width && point.y >= 0 && point.y < s.height;
}
int hoverFlag(HSQUIRRELVM vm) {
    auto flag = number(vm, 2);
    if (flag != floor(flag) || flag < 0 || flag > 1) throw std::runtime_error("Invalid sprite hover flag");
    return (int)flag;
}
SQInteger isOver(HSQUIRRELVM vm) {
    args(vm,1); auto flag = hoverFlag(vm);
    // ponytail: flag 1 is touch; this host reports no contacts, like touchCount.
    sq_pushbool(vm, flag == 0 && hovered(vm, sprite(vm)) ? SQTrue : SQFalse); return 1;
}
SQInteger isDown(HSQUIRRELVM vm) {
    args(vm,1); auto flag = hoverFlag(vm);
    auto pressed = tn_mouse_left(vm); 
    sq_pushbool(vm, flag == 0 && hovered(vm, sprite(vm)) && (pressed == 2 || pressed == 3) ? SQTrue : SQFalse); return 1;
}
SQInteger isUp(HSQUIRRELVM vm) {
    args(vm,0);
    sq_pushbool(vm, hovered(vm, sprite(vm)) && tn_mouse_left(vm) == 1 ? SQTrue : SQFalse); return 1;
}
SQInteger isPlaying(HSQUIRRELVM vm) { args(vm,0); auto &s=sprite(vm); sq_pushbool(vm,s.movie?tn_movie_playing(s.movie):s.captureActive);return 1; }
SQInteger isDeleted(HSQUIRRELVM vm) { args(vm,0); sq_pushbool(vm,sprite(vm).width==0||sprite(vm).height==0);return 1; }
SQInteger getErase(HSQUIRRELVM vm) { args(vm,0); sq_pushinteger(vm,sprite(vm).erased); return 1; }
template<int mode> SQInteger getVector(HSQUIRRELVM vm) {
    args(vm,0); auto &s=sprite(vm); double values[]={mode==0?s.x:mode==1?s.scaleX:s.width,mode==0?s.y:mode==1?s.scaleY:s.height,mode==0?s.z:0};
    sq_pushroottable(vm);
    for(int i=0;i<(mode==0?3:2);++i) { auto name="SQMATH_RET_"+std::to_string(i+1); sq_pushstring(vm,name.c_str(),-1); sq_pushfloat(vm,values[i]); sq_newslot(vm,-3,SQFalse); }
    sq_pop(vm,1); return 0;
}
SQInteger getFade(HSQUIRRELVM vm) { args(vm,0); sq_pushfloat(vm,sprite(vm).alpha); return 1; }
template<SQFUNCTION function> SQInteger checked(HSQUIRRELVM vm) { try{return function(vm);} catch(const std::exception &e){return sq_throwerror(vm,e.what());} }
}
struct Method {const char *name; SQFUNCTION fn;};
    static const Method spriteMethods[]={{"constructor",checked<construct>},{"createScreen",checked<createScreen>},{"createColor",checked<createColor>},{"create",checked<create>},{"setColor",checked<setColor>},{"getColor",checked<getColor>},{"setBlendMode",checked<blend>},{"setPriority",checked<priority>},{"getPriority",checked<getPriority>},{"setTimeScale",checked<timeScale>},{"setActionCompatibleMode",checked<actionCompatibleMode>},{"isMoving",checked<isMoving>},{"isScaling",checked<isScaling>},{"isRotating",checked<isRotating>},{"rotate",checked<rotate>},{"getRotate",checked<getRotate>},{"getRotateTimer",checked<getTrackTimer<&Sprite::rotation>>},{"setRotateTimer",checked<setTrackTimer<&Sprite::rotation>>},{"getUVOffset",checked<getUVOffset>},{"setUVOffset",checked<setUVOffset>},{"getTransitionFilename",checked<transitionFile>},{"scroll",checked<scrollTo>},{"getScroll",checked<getScroll>},{"getScrollTimer",checked<getTrackTimer<&Sprite::scroll>>},{"setScrollTimer",checked<setTrackTimer<&Sprite::scroll>>},{"moveVertex",checked<moveVertex>},{"getVertexMove",checked<getVertexMove>},{"getMoveVertexTimer",checked<getVertexTimer>},{"setMoveVertexTimer",checked<setVertexTimer>},{"getColorTimer",checked<getColorTimer>},{"setColorTimer",checked<setColorTimer>},{"setCenter",checked<setCenter>},{"setClickable",checked<setClickable>},{"setChangeCursor",checked<setChangeCursor>},{"splitFace",checked<splitFace>},{"clearSplitAction",checked<clearSplitAction>},{"pushSplitAction",checked<pushSplitAction>},{"beginSplitAction",checked<beginSplitAction>},{"getSplitActionTimer",checked<getSplitTimer>},{"setSplitActionTimer",checked<setSplitTimer>},{"setSpline",checked<setSpline>},{"beginSpline",checked<beginBezier>},{"resetSpline",checked<resetBezier>},{"getSplineTimer",checked<getBezierTimer>},{"setSplineTimer",checked<setBezierTimer>},{"createScene",checked<createScreen>},{"createSubresource",checked<create>},{"addSoundGroup",checked<addSoundGroup>},{"setVolumeControlFadeTime",checked<setVolumeControlFadeTime>},{"getVolume",checked<getMovieVolume>},{"seek",checked<movieSeekTo>},{"onResume",checked<movieResume>},{"isCaptureEnabled",checked<isPlaying>},{"isTransitioning",checked<isTransitioning>},{"getTransitionTimer",checked<getTransitionTimer>},{"setTransitionTimer",checked<setTransitionTimer>},{"isShaking",checked<isShaking>},{"getShakeTimer",checked<getShakeTimer>},{"setShakeTimer",checked<setShakeTimer>},{"isFading",checked<isFading>},{"getFadeTimer",checked<fadeTimer>},{"setFadeTimer",checked<setFadeTimer>},{"fade",checked<fade>},{"getFade",checked<getFade>},{"getSize",checked<getVector<2>>},{"getMove",checked<getVector<0>>},{"getScale",checked<getVector<1>>},{"move",checked<move>},{"scale",checked<scale>},{"setErase",checked<erase>},{"getErase",checked<getErase>},{"transition",checked<transition>},{"isDeletedTexture",checked<isDeleted>},{"stop",checked<stop>},{"isPlaying",checked<isPlaying>},{"isOver",checked<isOver>},{"isDown",checked<isDown>},{"isUp",checked<isUp>},{"setTextureFiltering",checked<setFiltering>},{"setPivot",checked<setPivot>},{"link",checked<linkSprite>},{"setSurface",checked<setSurface>},{"setBezier",checked<setBezier>},{"beginBezier",checked<beginBezier>},{"resetBezier",checked<resetBezier>},{"getBezierTimer",checked<getBezierTimer>},{"setBezierTimer",checked<setBezierTimer>},{"createMovie",checked<createMovie>},{"play",checked<moviePlay>},{"pause",checked<moviePause>},{"getDurationTime",checked<movieTime<0>>},{"getRemainTime",checked<movieTime<1>>},{"isPaused",checked<moviePaused>},{"stop",checked<movieHalt>},{"setLoop",checked<movieLoop>},{"setVolume",checked<movieVolume>},{"setMask",checked<setMask>},{"setNegaposiPower",checked<setEffectPower<&Sprite::negaposi>>},{"setMonochromePower",checked<setMonochromePower>},{"setSepiaPower",checked<setEffectPower<&Sprite::sepia>>},{"setShadingPower",checked<setEffectPower<&Sprite::shade>>},{"setShadingParameter",checked<setShadingParameter>},{"setBlur",checked<motionBlur>},{"getNegaposiPower",checked<getEffectPower<&Sprite::negaposi>>},{"getMonochromePower",checked<getEffectPower<&Sprite::mono>>},{"getMonochromeCb",checked<getEffectValue<&Sprite::monoCb>>},{"getMonochromeCr",checked<getEffectValue<&Sprite::monoCr>>},{"getSepiaPower",checked<getEffectPower<&Sprite::sepia>>},{"getShadingPower",checked<getEffectPower<&Sprite::shade>>},{"getShadingLevel",checked<getEffectValue<&Sprite::shadeLevel>>},{"getShadingDensity",checked<getEffectValue<&Sprite::shadeDensity>>},{"getNegaposiPowerTimer",checked<getTrackTimer<&Sprite::negaposi>>},{"setNegaposiPowerTimer",checked<setTrackTimer<&Sprite::negaposi>>},{"getMonochromePowerTimer",checked<getTrackTimer<&Sprite::mono>>},{"setMonochromePowerTimer",checked<setTrackTimer<&Sprite::mono>>},{"getSepiaPowerTimer",checked<getTrackTimer<&Sprite::sepia>>},{"setSepiaPowerTimer",checked<setTrackTimer<&Sprite::sepia>>},{"getShadingPowerTimer",checked<getTrackTimer<&Sprite::shade>>},{"setShadingPowerTimer",checked<setTrackTimer<&Sprite::shade>>},{"shake",checked<shakeStart<false>>},{"randomShake",checked<shakeStart<true>>},{"saveImage",checked<saveImage>},{"setCamera",checked<setCamera>},{"move3D",checked<move3D>}};

static SQInteger fbZero(HSQUIRRELVM vm){sq_pushinteger(vm,0);return 1;}
static SQInteger fbFalse(HSQUIRRELVM vm){sq_pushbool(vm,SQFalse);return 1;}
static SQInteger fbString(HSQUIRRELVM vm){sq_pushstring(vm,"",0);return 1;}
static SQInteger fbList(HSQUIRRELVM vm){sq_newarray(vm,0);return 1;}
static SQInteger fbVec2(HSQUIRRELVM vm){sq_newarray(vm,0);for(int i=0;i<2;i++){sq_pushfloat(vm,0);sq_arrayappend(vm,-2);}return 1;}
static SQInteger fbNoop(HSQUIRRELVM vm){return 0;}
static SQInteger fbTrue(HSQUIRRELVM vm){sq_pushbool(vm,SQTrue);return 1;}
void tn_add_state_fallbacks(HSQUIRRELVM vm) {
    struct M{const char *name; SQFUNCTION fn;};
    static const char *const timers[]={"Move","Scale","Rotate","Color","MoveVertex","Scroll","Spline","SplitAction","Transition","Shake","Volume","Bezier","Typing","Morph","Pan","Frequency","Timeline","TimeScale","EffectTimeScale","LightTimeScale","LayerActiveMotion"};
    std::vector<M> list;
    static std::vector<std::string> names;
    names.clear();
    for(auto t:timers){names.push_back(std::string("get")+t+"Timer");names.push_back(std::string("set")+t+"Timer");}
    for(auto n:{"setTimeScale","getTimeScalePower","setTimeScalePower","getDurationTime","getRemainTime","setDurationTime","setRemainTime","setUVOffset","transition_file","transition_timer","setPaused"})names.push_back(n);
    for(auto &n:names){
        SQFUNCTION fn=n[0]=='s'||n.find("transition_")==0?fbNoop:fbZero;
        list.push_back({n.c_str(),fn});
    }
    list.push_back({"serialize",tn_visual_serialize});list.push_back({"deserialize",tn_visual_deserialize});list.push_back({"getTransitionFilename",fbString});list.push_back({"isPaused",fbFalse});list.push_back({"getUVOffset",fbVec2});
    list.push_back({"getFontFileList",fbList});list.push_back({"getParticleFileList",fbList});list.push_back({"getTextureFileList",fbList});list.push_back({"getSoundGroupList",fbList});
    for(auto &m:list){
        sq_pushstring(vm,m.name,-1);
        if(SQ_SUCCEEDED(sq_get(vm,-2))){sq_pop(vm,1);continue;}
        sq_pushstring(vm,m.name,-1);sq_newclosure(vm,m.fn,0);sq_newslot(vm,-3,SQFalse);
    }
}
void tn_register_sprite(HSQUIRRELVM vm) {
    sq_pushroottable(vm); sq_pushstring(vm,"SQSprite",-1); sq_newclass(vm,SQFalse); sq_settypetag(vm,-1,&spriteTag);
    for(auto m:spriteMethods){sq_pushstring(vm,m.name,-1);sq_newclosure(vm,m.fn,0);sq_setnativeclosurename(vm,-1,m.name);sq_newslot(vm,-3,SQFalse);}
    tn_register_effect_methods(vm,checked<effectMethod>);
    tn_add_state_fallbacks(vm);
    sq_newslot(vm,-3,SQFalse);
    sq_pop(vm,1);
}
void tn_register_mask(HSQUIRRELVM vm) {
    sq_pushroottable(vm); sq_pushstring(vm,"SQSpriteMask",-1); sq_newclass(vm,SQFalse); sq_settypetag(vm,-1,&maskTag);
    for(auto m:spriteMethods){if(!strcmp(m.name,"constructor"))continue;sq_pushstring(vm,m.name,-1);sq_newclosure(vm,m.fn,0);sq_setnativeclosurename(vm,-1,m.name);sq_newslot(vm,-3,SQFalse);}
    struct Method {const char *name; SQFUNCTION fn;};
    const Method methods[]={{"constructor",checked<maskConstruct>},{"setDiffuseOnly",checked<setDiffuseOnly>}};
    for(auto m:methods){sq_pushstring(vm,m.name,-1);sq_newclosure(vm,m.fn,0);sq_setnativeclosurename(vm,-1,m.name);sq_newslot(vm,-3,SQFalse);}
    tn_register_effect_methods(vm,checked<effectMethod>);
    tn_add_state_fallbacks(vm);
    sq_newslot(vm,-3,SQFalse);
    sq_pop(vm,1);
}
void tn_register_render_target(HSQUIRRELVM vm) {
    sq_pushroottable(vm); sq_pushstring(vm,"SQSpriteRenderTarget",-1); sq_newclass(vm,SQFalse); sq_settypetag(vm,-1,&renderTargetTag);
    for(auto m:spriteMethods){if(!strcmp(m.name,"constructor"))continue;sq_pushstring(vm,m.name,-1);sq_newclosure(vm,m.fn,0);sq_setnativeclosurename(vm,-1,m.name);sq_newslot(vm,-3,SQFalse);}
    struct Method {const char *name; SQFUNCTION fn;};
    const Method methods[]={{"constructor",checked<rtConstruct>},{"create",checked<rtCreate>},{"setDelayRendering",checked<rtDelay>},{"createCustomEffect",checked<rtEffect>},{"setCustomEffectParameter",checked<rtEffectParam>},{"setCopyTarget",checked<rtCopyTarget>},{"isCaptureEnabled",checked<isPlaying>},{"isPlaying",checked<isPlaying>},{"saveImage",checked<saveImage>},{"clear",checked<rtClear>},{"setCaptureTarget",checked<rtCopyTarget>}};
    for(auto m:methods){sq_pushstring(vm,m.name,-1);sq_newclosure(vm,m.fn,0);sq_setnativeclosurename(vm,-1,m.name);sq_newslot(vm,-3,SQFalse);}
    tn_register_effect_methods(vm,checked<effectMethod>);
    tn_add_state_fallbacks(vm);
    sq_newslot(vm,-3,SQFalse);
    sq_pop(vm,1);
}
void tn_advance_sprites(HSQUIRRELVM vm, double seconds) {
    for(auto pointer:tn_sprites(vm)) {
        auto &s=*static_cast<Sprite *>(pointer);
        if(s.fadeElapsed<s.fadeDuration) {
            s.fadeElapsed=std::min(s.fadeDuration,s.fadeElapsed+seconds*1000*s.timeScale);
            s.alpha=s.fadeFrom+(s.fadeTarget-s.fadeFrom)*tempoProgress(s.fadeTempo,s.fadeElapsed/s.fadeDuration);
        }
        if(s.moveElapsed<s.moveDuration) {
            s.moveElapsed=std::min(s.moveDuration,s.moveElapsed+seconds*1000*s.timeScale);
            auto progress=tempoProgress(s.moveTempo,s.moveElapsed/s.moveDuration);
            s.x=s.moveFromX+(s.moveTargetX-s.moveFromX)*progress;s.y=s.moveFromY+(s.moveTargetY-s.moveFromY)*progress;
            s.z=s.moveFromZ+(s.moveTargetZ-s.moveFromZ)*progress;
        }
        if(s.bezElapsed<s.bezDuration) {
            s.bezElapsed=std::min(s.bezDuration,s.bezElapsed+seconds*1000*s.timeScale);
            bezierSample(s);
        }
        auto elapsed=seconds*1000*s.timeScale;
        if(s.movie) if(auto frame=tn_movie_advance(s.movie,seconds*s.timeScale)) { if(s.image) CGImageRelease(s.image); s.image=frame; }
        s.rotation.advance(elapsed); s.scroll.advance(elapsed); s.wipe.advance(elapsed); s.effects.advance(elapsed); s.splitProgress.advance(elapsed); s.trailClock+=elapsed;
        s.shade.advance(elapsed); s.sepia.advance(elapsed); s.negaposi.advance(elapsed); s.mono.advance(elapsed);
        if(s.shakeElapsed<s.shakeDuration) { s.shakeElapsed=std::min(s.shakeDuration,s.shakeElapsed+elapsed); shakeSample(s); }
        for(auto &track:s.vertexMoves) track.advance(elapsed);
        for(int vertex=0;vertex<4;++vertex) if(s.colorTracks[vertex].active()) { s.colorTracks[vertex].advance(elapsed); s.colors[vertex]=s.colorTracks[vertex].value; }
        if(s.scaleElapsed<s.scaleDuration) {
            s.scaleElapsed=std::min(s.scaleDuration,s.scaleElapsed+seconds*1000*s.timeScale);
            auto progress=tempoProgress(s.scaleTempo,s.scaleElapsed/s.scaleDuration);
            s.scaleX=s.scaleFromX+(s.scaleTargetX-s.scaleFromX)*progress;s.scaleY=s.scaleFromY+(s.scaleTargetY-s.scaleFromY)*progress;
        }
    }
}
namespace {
// Vertex order: 0 top-left, 1 top-right, 2 bottom-left, 3 bottom-right. Colours blend bilinearly across the quad.
void shadePixels(uint8_t *pixels, size_t width, size_t height, const std::array<std::array<double,3>,4> &colors, bool fill) {
    for(size_t y=0;y<height;++y) {
        double v=height>1?double(y)/(height-1):0;
        for(size_t x=0;x<width;++x) {
            double u=width>1?double(x)/(width-1):0;
            auto pixel=pixels+(y*width+x)*4;
            for(int channel=0;channel<3;++channel) {
                double top=colors[0][channel]+(colors[1][channel]-colors[0][channel])*u, bottom=colors[2][channel]+(colors[3][channel]-colors[2][channel])*u;
                double factor=top+(bottom-top)*v;
                pixel[channel]=fill?(uint8_t)std::lround(factor*255):(uint8_t)std::lround(pixel[channel]*factor);
            }
            if(fill) pixel[3]=255;
        }
    }
}
CGContextRef bitmapContext(std::vector<uint8_t> &pixels, size_t width, size_t height, CGImageRef source) {
    auto space=CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    auto context=CGBitmapContextCreate(pixels.data(),width,height,8,width*4,space,kCGImageAlphaPremultipliedLast); CGColorSpaceRelease(space);
    if(!context) throw std::runtime_error("Cannot allocate sprite shading buffer");
    if(source) CGContextDrawImage(context,CGRectMake(0,0,width,height),source);
    return context;
}
CGImageRef gradientImage(const std::array<std::array<double,3>,4> &colors) {
    const size_t size=64; std::vector<uint8_t> pixels(size*size*4);
    shadePixels(pixels.data(),size,size,colors,true);
    auto context=bitmapContext(pixels,size,size,nullptr);
    auto image=CGBitmapContextCreateImage(context); CGContextRelease(context);
    if(!image) throw std::runtime_error("Cannot render sprite gradient");
    return image;
}
// Per-pixel coverage for a wipe at `level`: rule pixels darker than the level are in, with a soft edge.
CGImageRef wipeMask(const Sprite &s, double level) {
    size_t count=s.wipeRule.size();
    auto data=CFDataCreateMutable(nullptr,count); if(!data) return nullptr;
    CFDataSetLength(data,count); auto out=CFDataGetMutableBytePtr(data);
    double soft=std::max(s.wipeSoftness,1.0/255), edge=level*(1+soft);
    uint8_t table[256];
    for(int v=0;v<256;++v) { double a=(edge-v/255.0)/soft; table[v]=(uint8_t)std::lround(255*(a<0?0:a>1?1:a)); }
    for(size_t i=0;i<count;++i) out[i]=table[s.wipeRule[i]];
    auto provider=CGDataProviderCreateWithCFData(data); CFRelease(data);
    auto gray=CGColorSpaceCreateDeviceGray();
    auto image=CGImageCreate(s.wipeWidth,s.wipeHeight,8,8,s.wipeWidth,gray,kCGImageAlphaNone,provider,nullptr,true,kCGRenderingIntentDefault);
    CGColorSpaceRelease(gray); CGDataProviderRelease(provider);
    return image;
}
CGImageRef shadedImage(Sprite &s) {
    bool plain=true; for(auto &c:s.colors) for(auto v:c) if(v!=1) plain=false;
    if(plain) return s.image;
    if(s.shaded&&s.shadedSource==s.image&&s.shadedColors==s.colors) return s.shaded;
    size_t width=CGImageGetWidth(s.image),height=CGImageGetHeight(s.image);
    std::vector<uint8_t> pixels(width*height*4);
    auto context=bitmapContext(pixels,width,height,s.image);
    // Premultiplied pixels: scaling the colour channels tints the image and leaves its coverage alone.
    shadePixels(pixels.data(),width,height,s.colors,false);
    auto image=CGBitmapContextCreateImage(context); CGContextRelease(context);
    if(!image) throw std::runtime_error("Cannot render sprite tint");
    if(s.shaded) CGImageRelease(s.shaded); if(s.shadedSource) CGImageRelease(s.shadedSource);
    s.shaded=image; s.shadedSource=CGImageRetain(s.image); s.shadedColors=s.colors;
    return image;
}
// Premultiplied pixels: every grade keeps a colour channel at or below its alpha.
void gradePixels(std::vector<uint8_t> &pixels, double mono, double sepia, double negaposi) {
    for(size_t i=0;i<pixels.size();i+=4) {
        double r=pixels[i],g=pixels[i+1],b=pixels[i+2],a=pixels[i+3];
        if(negaposi>0) { r+=(a-r-r)*negaposi; g+=(a-g-g)*negaposi; b+=(a-b-b)*negaposi; }
        double grey=0.299*r+0.587*g+0.114*b;
        if(mono>0) { r+=(grey-r)*mono; g+=(grey-g)*mono; b+=(grey-b)*mono; }
        if(sepia>0) { r+=(std::min(a,grey*1.07)-r)*sepia; g+=(grey*0.74-g)*sepia; b+=(grey*0.43-b)*sepia; }
        pixels[i]=(uint8_t)std::lround(r); pixels[i+1]=(uint8_t)std::lround(g); pixels[i+2]=(uint8_t)std::lround(b);
    }
}
// ponytail: the original runs these as pixel shaders; the blur reach per shading level (3, 9 and 15 pixels at full power
// for LOW, MIDDLE and HIGH) is an estimate until a capture from the Windows engine pins it.
CGImageRef effectImage(HSQUIRRELVM vm, Sprite &s, CGImageRef base) {
    double sigma=s.shade.value[0]*(3+3*s.shadeLevel), mono=s.mono.value[0], sepia=s.sepia.value[0], negaposi=s.negaposi.value[0];
    std::vector<double> key {sigma,mono,sepia,negaposi,s.monoCb,s.monoCr};
    for(auto &track:s.effects.tracks)for(double v:track.value)key.push_back(v);
    key.push_back(s.effects.ripplePhase);key.push_back(s.effects.rasterPhase);
    for(double v:s.effects.radialCenter)key.push_back(v);for(double v:s.effects.direction)key.push_back(v);
    key.push_back(s.effects.dither);key.push_back(s.effects.ditherX);key.push_back(s.effects.ditherY);
    key.insert(key.end(),s.customParameters.begin(),s.customParameters.end());
    bool dynamicMap=!s.effects.displacement.empty()||!s.effects.ditherFile.empty()||!s.customShader.empty();
    if(!dynamicMap&&s.effected&&s.effectedSource==base&&s.effectedKey==key)return s.effected;
    TNEffects fx=s.effects;
    auto param=[&](size_t i,double fallback=0.0){return i<s.customParameters.size()?s.customParameters[i]:fallback;};
    auto assign=[&](TNEffects::Kind kind,std::array<double,3> values){fx.tracks[kind].value=values;};
    if(s.customShader=="psnegaposi")negaposi=std::max(0.0,std::min(1.0,param(0,1)));
    else if(s.customShader=="psmonochrome")mono=std::max(0.0,std::min(1.0,param(0,1)));
    else if(s.customShader=="pssepia")sepia=std::max(0.0,std::min(1.0,param(0,1)));
    else if(s.customShader=="pshsv"){assign(TNEffects::hue,{{param(0),0,0}});assign(TNEffects::saturation,{{param(1),0,0}});assign(TNEffects::brightness,{{param(2),0,0}});}
    else if(s.customShader=="pscolorlevel")assign(TNEffects::level,{{param(0),param(1,1),param(2,1)}});
    else if(s.customShader=="psbloom")assign(TNEffects::glow,{{param(0,1),0,0}});
    else if(s.customShader.find("gaussian")!=std::string::npos)sigma=std::max(0.0,param(0,3));
    else if(s.customShader=="psripple"||s.customShader=="pslens"){bool ripple=s.customShader=="psripple";assign(ripple?TNEffects::rippleCenter:TNEffects::lensCenter,{{param(0),param(1),0}});assign(ripple?TNEffects::ripple:TNEffects::lens,{{param(2),param(3),param(4)}});}
    else if(s.customShader=="psraster")assign(TNEffects::raster,{{param(0),param(1),param(2)}});
    else if(s.customShader=="psradialblur"||s.customShader=="psdirectionalblur"){bool radial=s.customShader=="psradialblur";(radial?fx.radialCenter:fx.direction)={{param(0),param(1)}};assign(radial?TNEffects::radial:TNEffects::directional,{{param(2),0,0}});}
    auto image=tn_blur_image(base,sigma);
    if(mono!=0||sepia!=0||negaposi!=0){size_t w=CGImageGetWidth(image),h=CGImageGetHeight(image);std::vector<uint8_t> pixels(w*h*4);auto context=bitmapContext(pixels,w,h,image);gradePixels(pixels,mono,sepia,negaposi);
        if(mono!=0&&(s.monoCb!=0||s.monoCr!=0))for(size_t i=0;i<pixels.size();i+=4){double a=pixels[i+3];double tint[]={1.402*s.monoCr,-.344136*s.monoCb-.714136*s.monoCr,1.772*s.monoCb};for(int c=0;c<3;++c)pixels[i+c]=uint8_t(std::lround(std::max(0.0,std::min(a,pixels[i+c]+tint[c]*a*mono))));}
        auto graded=CGBitmapContextCreateImage(context);CGContextRelease(context);CGImageRelease(image);image=graded;}
    CGImageRef map=nullptr,dither=nullptr;
    auto texture=[&](const std::string &name)->CGImageRef{if(name.empty())return nullptr;for(auto p:tn_sprites(vm)){auto &other=*static_cast<Sprite *>(p);if(other.name==name&&other.image)return CGImageRetain(other.image);}return name.find('/')!=std::string::npos?tn_resource_image(vm,name):nullptr;};
    try {map=texture(s.effects.displacement);dither=texture(s.effects.ditherFile);auto filtered=tn_effect_image(image,fx,map,dither);CGImageRelease(image);image=filtered;}catch(...){if(map)CGImageRelease(map);if(dither)CGImageRelease(dither);CGImageRelease(image);throw;}
    if(map)CGImageRelease(map);if(dither)CGImageRelease(dither);
    if(s.effected)CGImageRelease(s.effected);if(s.effectedSource)CGImageRelease(s.effectedSource);s.effected=image;s.effectedSource=CGImageRetain(base);s.effectedKey=key;return image;
}
}
namespace {
// Top-left game coordinates on a canvas whose CGImage comes out upright.
CGContextRef makeCanvas(int width, int height) {
    auto space=CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    auto context=CGBitmapContextCreate(nullptr,width,height,8,0,space,kCGImageAlphaPremultipliedLast); CGColorSpaceRelease(space);
    if(!context) throw std::runtime_error("Cannot allocate sprite render target");
    CGContextTranslateCTM(context,0,height); CGContextScaleCTM(context,1,-1);
    return context;
}
// Masks rasterised while composing one frame, so a mask shared by many sprites is drawn once per canvas size.
struct MaskCache {
    struct Entry { Sprite *mask; size_t width, height; CGImageRef image; };
    std::vector<Entry> entries;
    ~MaskCache() { for(auto &entry:entries) if(entry.image) CGImageRelease(entry.image); }
};
void drawSprite(HSQUIRRELVM vm, CGContextRef context, Sprite &s, MaskCache &masks, bool coverage=false);
Sprite *maskNamed(HSQUIRRELVM vm, const std::string &name) {
    for(auto pointer:tn_sprites(vm)) { auto &other=*static_cast<Sprite *>(pointer); if(other.mask&&other.name==name) return &other; }
    return nullptr;
}
// Where a mask lets pixels through on a canvas: its picture (or colour rectangle) placed, scaled and faded like any
// sprite, read through its alpha. Mask images are white with the shape in the alpha channel.
CGImageRef maskCoverage(HSQUIRRELVM vm, Sprite &mask, size_t width, size_t height) {
    auto data=CFDataCreateMutable(nullptr,width*height); if(!data) return nullptr;
    CFDataSetLength(data,width*height);
    auto context=CGBitmapContextCreate(CFDataGetMutableBytePtr(data),width,height,8,width,nullptr,kCGImageAlphaOnly);
    if(!context) { CFRelease(data); return nullptr; }
    CGContextTranslateCTM(context,0,height); CGContextScaleCTM(context,1,-1);
    MaskCache none; drawSprite(vm,context,mask,none,true);
    CGContextRelease(context);
    auto provider=CGDataProviderCreateWithCFData(data); CFRelease(data);
    auto gray=CGColorSpaceCreateDeviceGray();
    auto image=CGImageCreate(width,height,8,8,width,gray,kCGImageAlphaNone,provider,nullptr,false,kCGRenderingIntentDefault);
    CGColorSpaceRelease(gray); CGDataProviderRelease(provider);
    return image;
}
CGImageRef cachedCoverage(HSQUIRRELVM vm, const std::string &name, size_t width, size_t height, MaskCache &masks) {
    auto mask=maskNamed(vm,name);
    // A mask that is gone or never got a picture leaves the sprite whole instead of hiding it.
    if(!mask||mask->width==0||mask->height==0) return nullptr;
    for(auto &entry:masks.entries) if(entry.mask==mask&&entry.width==width&&entry.height==height) return entry.image;
    auto image=maskCoverage(vm,*mask,width,height);
    masks.entries.push_back({mask,width,height,image});
    return image;
}
// CCommandAction already resolves Center/Middle to top-left coordinates.
// With `coverage` the sprite is a mask being rasterised: it draws even though masks never show on screen.
void drawSpriteBody(HSQUIRRELVM vm, CGContextRef context, Sprite &s, MaskCache &masks, bool coverage) {
    if((s.erased&&!coverage)||s.width==0||s.height==0) return;
        double alpha = s.alpha < 0 ? 0 : s.alpha > 1 ? 1 : s.alpha;
        double level = s.wipe.value[0];
        if (level <= 0) return;
        // Without a rule image the wipe is a plain fade.
        if (level < 1 && s.wipeRule.empty()) alpha *= level;
        // Core Graphics still rasterises a layer drawn at alpha 0, so skip it outright. Copy blending would clear what
        // lies below, and masks, render targets and trail sources keep the full path.
        if (alpha <= 0 && !coverage && !s.mask && !s.target && s.trailMax == 0 && s.trails.empty() && s.blend != kCGBlendModeCopy) return;
        CGContextSaveGState(context);
        if(!coverage&&!s.mask&&!s.maskName.empty()) {
            size_t canvasWidth=CGBitmapContextGetWidth(context),canvasHeight=CGBitmapContextGetHeight(context);
            if(auto image=cachedCoverage(vm,s.maskName,canvasWidth,canvasHeight,masks)) {
                // The coverage is upright and the canvas is flipped, so flip only for the clip.
                CGContextTranslateCTM(context,0,canvasHeight); CGContextScaleCTM(context,1,-1);
                CGContextClipToMask(context,CGRectMake(0,0,canvasWidth,canvasHeight),image);
                CGContextScaleCTM(context,1,-1); CGContextTranslateCTM(context,0,-(double)canvasHeight);
            }
        }
        CGContextSetAlpha(context,alpha); CGContextSetBlendMode(context,coverage?kCGBlendModeNormal:s.blend);
        std::string cameraName=s.hasCamera?s.camera:s.spatial3D?tn_scene_camera(vm):std::string();bool projected=!cameraName.empty();
        bool mesh=projected||s.splitRows>1||s.splitColumns>1||s.scroll.value[0]!=0||s.scroll.value[1]!=0;
        for(auto &v:s.vertexMoves)if(v.value[0]!=0||v.value[1]!=0)mesh=true;
        if(mesh&&!coverage&&!s.mask) {
            auto ramp=s.image?nullptr:gradientImage(s.colors);
            auto picture=CGImageRetain(effectImage(vm,s,s.image?shadedImage(s):ramp));if(ramp)CGImageRelease(ramp);
            if(level<1&&!s.wipeRule.empty()){auto mask=wipeMask(s,level);auto canvas=makeCanvas(int(s.width),int(s.height));CGContextTranslateCTM(canvas,0,s.height);CGContextScaleCTM(canvas,1,-1);CGContextClipToMask(canvas,CGRectMake(0,0,s.width,s.height),mask);CGImageRelease(mask);CGContextDrawImage(canvas,CGRectMake(0,0,s.width,s.height),picture);auto clipped=CGBitmapContextCreateImage(canvas);CGContextRelease(canvas);CGImageRelease(picture);picture=clipped;}
            int rows=s.splitRows,columns=s.splitColumns;std::vector<TNVertex> vertices;std::vector<unsigned> indices;
            auto transform=worldTransform(vm,s);
            auto field=[](const Sprite::SplitAction &a,const std::string &name,double fallback=0.0){for(auto &v:a.values)if(v.first==name)return v.second;return fallback;};
            auto distribution=[&](const Sprite::SplitAction &a,const std::string &name,double cx,double cy,double random,bool scalar=false){
                double dx=(cx-field(a,name+".center.x"))/std::max(1.0,s.width),dy=(cy-field(a,name+".center.y"))/std::max(1.0,s.height);
                if(field(a,name+".aspect")!=0)dx*=s.width/std::max(1.0,s.height);
                double vx=field(a,name+".dir.x"),vy=field(a,name+".dir.y"),vz=field(a,name+".dir.z"),length=std::hypot(dx,dy),direction=std::hypot(vx,vy);
                double front=field(a,name+".dist_edge.front",1),side=field(a,name+".dist_edge.side",1),position=length;
                if(direction>1e-6){double forward=(dx*vx+dy*vy)/direction,lateral=(dx*vy-dy*vx)/direction;position=std::hypot(front>0?forward/front:0,side>0?lateral/side:0);}
                position=std::max(0.0,std::min(1.0,position));if(field(a,name+".inv")!=0)position=1-position;
                double value=field(a,name+".dist_min")+(field(a,name+".dist_max")-field(a,name+".dist_min"))*position;
                value+=(field(a,name+".dist_rand_min")+(field(a,name+".dist_rand_max")-field(a,name+".dist_rand_min"))*random)*position;
                value+=field(a,name+".rand_min")+(field(a,name+".rand_max")-field(a,name+".rand_min"))*random;
                if(scalar)return std::array<double,3>{{value,0,0}};
                if(vx==0&&vy==0&&vz==0&&length>1e-6){vx=dx/length;vy=dy/length;}
                int mask=int(field(a,name+".mask",7));return std::array<double,3>{{mask&1?value*vx:0,mask&2?value*vy:0,mask&4?value*vz:0}};
            };
            // shortcut: distribution curves approximate Mware's split physics; calibrate against Windows captures.
            auto integral=[](double velocity,double acceleration,double drag,double time){if(drag<=1e-6)return velocity*time+acceleration*time*time/2;double factor=-std::expm1(-drag*time)/drag;return velocity*factor+acceleration/drag*(time-factor);};
            uint32_t seed=s.splitSeed;auto random=[&](){seed=seed*1664525u+1013904223u;return double(seed>>8)/double(1<<24);};
            std::vector<std::array<double,2>> grid(size_t(rows+1)*(columns+1));for(int r=0;r<=rows;++r)for(int c=0;c<=columns;++c){double x=double(c)/columns*s.width,y=double(r)/rows*s.height;if(!s.splitRegular){if(c>0&&c<columns)x+=(random()-.5)*s.width/columns*.5;if(r>0&&r<rows)y+=(random()-.5)*s.height/rows*.5;}grid[size_t(r)*(columns+1)+c]={{x,y}};}
            for(int row=0;row<rows;++row)for(int col=0;col<columns;++col){double cx=(col+.5)*s.width/columns,cy=(row+.5)*s.height/rows,rx=0,ry=0,rz=0,rnd=random();std::array<double,3> angles{{0,0,0}};double phase=s.splitProgress.value[0],offset=0;
                for(auto &action:s.splitActions){uint32_t actionSeed=uint32_t(field(action,"seed",s.splitSeed))+uint32_t(row*columns+col)*1664525u;actionSeed=actionSeed*1664525u+1013904223u;double noise=double(actionSeed>>8)/double(1<<24);
                    auto delay=distribution(action,"delay",cx,cy,noise,true);double actionTime=field(action,"time",s.splitProgress.duration),seconds=std::max(0.0,std::min(actionTime,phase*s.splitProgress.duration-offset-delay[0]*actionTime))/1000;
                    auto vel=distribution(action,"vel",cx,cy,noise),acc=distribution(action,"acc",cx,cy,noise),av=distribution(action,"ang_vel",cx,cy,noise),aa=distribution(action,"ang_acc",cx,cy,noise);double drag=std::max(0.0,field(action,"regist")),angleDrag=std::max(0.0,field(action,"ang_regist"));rx+=integral(vel[0],acc[0],drag,seconds);ry+=integral(vel[1],acc[1],drag,seconds);rz+=integral(vel[2],acc[2],drag,seconds);for(int i=0;i<3;++i)angles[i]+=integral(av[i],aa[i],angleDrag,seconds);offset+=actionTime;
                }
                if(s.splitActions.empty()){double seconds=s.splitProgress.value[0];rx=(cx-s.width/2)*seconds;ry=(cy-s.height/2)*seconds;angles[2]=(rnd-.5)*seconds*90;}
                double connection=1-s.splitLink;rx*=connection;ry*=connection;rz*=connection;for(auto &angle:angles)angle*=connection;
                unsigned base=unsigned(vertices.size());
                for(int corner=0;corner<4;++corner){double u=(col+(corner&1))/double(columns),v=(row+(corner>>1))/double(rows);auto gridPoint=grid[size_t(row+(corner>>1))*(columns+1)+col+(corner&1)];double x=gridPoint[0],y=gridPoint[1];u=x/s.width;v=y/s.height;
                    double mx=(1-v)*((1-u)*s.vertexMoves[0].value[0]+u*s.vertexMoves[1].value[0])+v*((1-u)*s.vertexMoves[2].value[0]+u*s.vertexMoves[3].value[0]),my=(1-v)*((1-u)*s.vertexMoves[0].value[1]+u*s.vertexMoves[1].value[1])+v*((1-u)*s.vertexMoves[2].value[1]+u*s.vertexMoves[3].value[1]);
                    auto fragment=rotatePoint({{x-cx,y-cy,0}},angles);x=cx+fragment[0]+mx+rx;y=cy+fragment[1]+my+ry;
                    auto point=CGPointApplyAffineTransform(CGPointMake(x,y),transform);TNVertex p{point.x,point.y,u+s.scroll.value[0]/s.width,v+s.scroll.value[1]/s.height,1};
                    if(projected){auto world=worldPoint(vm,s,x,y,rz+fragment[2]);if(!tn_camera_project(vm,cameraName,world[0],world[1],world[2],p,s.cameraDepth,s.cameraFov))p.clip=-1;}
                    vertices.push_back(p);
                }indices.insert(indices.end(),{base,base+1,base+2,base+1,base+3,base+2});
            }
            tn_draw_mesh(context,picture,vertices,indices,s.filtering,projected?1:.001,projected?tn_camera_far(vm,cameraName):1e30);CGImageRelease(picture);CGContextRestoreGState(context);return;
        }
        auto transform=worldTransform(vm,s);
        CGContextConcatCTM(context,transform);
        auto rect=CGRectMake(0,0,s.width,s.height);
        bool gradient=false; for(auto &c:s.colors) if(c!=s.colors[0]) gradient=true;
        // Images are stored top-down; flip once so the image, the gradient and the wipe mask share one orientation.
        CGContextTranslateCTM(context,0,s.height);CGContextScaleCTM(context,1,-1);
        if(level<1&&!s.wipeRule.empty()) if(auto coverage=wipeMask(s,level)) { CGContextClipToMask(context,rect,coverage); CGImageRelease(coverage); }
        auto body=rect;
        if(coverage){if(s.image){CGContextSetInterpolationQuality(context,kCGInterpolationMedium);CGContextDrawImage(context,body,s.image);}else CGContextFillRect(context,body);}
        else if(s.image&&!s.mask){CGContextSetInterpolationQuality(context,s.filtering?kCGInterpolationMedium:kCGInterpolationNone);CGContextDrawImage(context,body,effectImage(vm,s,shadedImage(s)));}
        else if(!s.target&&!s.mask&&(gradient||s.effects.active()||s.shade.value[0]!=0||s.sepia.value[0]!=0||s.mono.value[0]!=0||s.negaposi.value[0]!=0)){auto ramp=gradientImage(s.colors);CGContextSetInterpolationQuality(context,kCGInterpolationMedium);CGContextDrawImage(context,body,effectImage(vm,s,ramp));CGImageRelease(ramp);}
        else if(!s.target&&!s.mask){auto c=s.colors[0];CGContextSetRGBFillColor(context,c[0],c[1],c[2],1);CGContextFillRect(context,body);}
        CGContextRestoreGState(context);

}
void drawSprite(HSQUIRRELVM vm,CGContextRef context,Sprite &s,MaskCache &masks,bool coverage){
    bool custom=s.blendMode==3||s.blendMode==8||s.blendMode==10||(s.blendMode>=13&&s.blendMode<=16);
    if(coverage||(!custom&&s.trailMax==0)||s.erased){drawSpriteBody(vm,context,s,masks,coverage);return;}
    int width=int(CGBitmapContextGetWidth(context)),height=int(CGBitmapContextGetHeight(context));auto layer=makeCanvas(width,height);auto blend=s.blend;s.blend=kCGBlendModeNormal;
    try {drawSpriteBody(vm,layer,s,masks,false);s.blend=blend;}catch(...){s.blend=blend;CGContextRelease(layer);throw;}
    auto current=CGBitmapContextCreateImage(layer);CGContextRelease(layer);
    auto draw=[&](CGImageRef image,double alpha){CGImageRef blended=nullptr;if(custom){auto below=CGBitmapContextCreateImage(context);blended=tn_blend_image(below,image,s.blendMode,alpha);CGImageRelease(below);image=blended;alpha=1;}CGContextSaveGState(context);CGContextSetAlpha(context,alpha);CGContextSetBlendMode(context,custom?kCGBlendModeCopy:blend);double w=CGImageGetWidth(image),h=CGImageGetHeight(image);CGContextTranslateCTM(context,0,h);CGContextScaleCTM(context,1,-1);CGContextDrawImage(context,CGRectMake(0,0,w,h),image);CGContextRestoreGState(context);if(blended)CGImageRelease(blended);};
    auto trails=[&](){for(size_t i=0;i<s.trails.size();++i)draw(s.trails[i].image,s.trailAlpha*(i+1)/s.trails.size());};
    if(s.trailBehind)trails();draw(current,1);if(!s.trailBehind)trails();
    if(s.trailMax>0&&(s.trails.empty()||(s.trailClock>0&&s.trailClock>=s.trailLatency))){s.trailClock=0;s.trails.push_back({CGImageRetain(current),CGAffineTransformIdentity});while(int(s.trails.size())>s.trailMax){CGImageRelease(s.trails.front().image);s.trails.erase(s.trails.begin());}}
    CGImageRelease(current);
}
}
CGImageRef tn_render_sprites(HSQUIRRELVM vm, int width, int height) {
    if(width<=0||height<=0||width>8192||height>8192) throw std::runtime_error("Invalid render size");
    auto registry=tn_sprites(vm);
    MaskCache masks;
    std::stable_sort(registry.begin(),registry.end(),[](void *a,void *b){return static_cast<Sprite *>(a)->priority<static_cast<Sprite *>(b)->priority;});
    // Surfaces first: each one composes the sprites assigned to it. A second pass settles surfaces nested in surfaces.
    std::vector<Sprite *> surfaces;
    for(auto p:registry) { auto &s=*static_cast<Sprite *>(p); if(s.target&&!s.capture&&s.width>0&&s.height>0) surfaces.push_back(&s); }
    auto surfaceNamed=[&](const std::string &name)->Sprite * { if(name.empty()) return nullptr; for(auto surface:surfaces) if(surface->name==name) return surface; return nullptr; };
    for(int pass=0;pass<(surfaces.size()>1?2:1)&&!surfaces.empty();++pass) for(auto surface:surfaces) {
        auto canvas=makeCanvas((int)surface->width,(int)surface->height);
        if(!surface->copyTarget.empty())for(auto p:registry){auto &source=*static_cast<Sprite *>(p);if(&source!=surface&&source.name==surface->copyTarget&&source.image){CGContextSaveGState(canvas);CGContextTranslateCTM(canvas,0,surface->height);CGContextScaleCTM(canvas,1,-1);CGContextDrawImage(canvas,CGRectMake(0,0,surface->width,surface->height),source.image);CGContextRestoreGState(canvas);break;}}
        for(auto p:registry) { auto &member=*static_cast<Sprite *>(p); if(&member!=surface&&member.surface==surface->name) drawSprite(vm,canvas,member,masks); }
        auto composed=CGBitmapContextCreateImage(canvas); CGContextRelease(canvas);auto withText=tn_render_surface_texts(vm,composed,int(surface->width),int(surface->height),surface->name.c_str());CGImageRelease(composed);composed=withText;
        if(surface->image) CGImageRelease(surface->image); surface->image=composed;
    }
    for(auto p:registry){auto &s=*static_cast<Sprite *>(p);if(s.target&&s.capture&&!s.copyTarget.empty())for(auto q:registry){auto &source=*static_cast<Sprite *>(q);if(&source!=&s&&source.name==s.copyTarget&&source.image){auto copy=CGImageRetain(source.image);if(s.image)CGImageRelease(s.image);s.image=copy;break;}}}
    for(auto p:registry) {
        auto &s=*static_cast<Sprite *>(p); if(s.clipSource.empty()) continue;
        if(s.image) { CGImageRelease(s.image); s.image=nullptr; }
        if(auto surface=surfaceNamed(s.clipSource)) if(surface->image) s.image=CGImageCreateWithImageInRect(surface->image,CGRectMake(s.clipX,s.clipY,s.width,s.height));
    }
    auto context=makeCanvas(width,height);
    for(auto p:registry) {
        auto &s=*static_cast<Sprite *>(p);
        if(surfaceNamed(s.surface)) continue; // drawn inside its surface
        if(s.target&&s.capture&&s.copyTarget.empty()&&s.captureActive&&!s.erased&&s.width>0&&s.height>0) {
            // A running capture shows what is on screen beneath it, so moving or shaking it moves the whole picture.
            auto below=CGBitmapContextCreateImage(context);
            auto crop=below?CGImageCreateWithImageInRect(below,CGRectMake(0,0,std::min<double>(s.width,width),std::min<double>(s.height,height))):nullptr;
            if(below) CGImageRelease(below);
            if(crop) { if(s.image) CGImageRelease(s.image); s.image=crop; }
        }
        drawSprite(vm,context,s,masks);
    }
    auto image=CGBitmapContextCreateImage(context); CGContextRelease(context); return image;
}
// For the text renderer: an upright grey image of the named mask's coverage, or null when there is no such mask.
CGImageRef tn_mask_coverage(HSQUIRRELVM vm, const char *name, int width, int height) {
    auto mask=maskNamed(vm,name);
    if(!mask||mask->width==0||mask->height==0||width<=0||height<=0) return nullptr;
    return maskCoverage(vm,*mask,width,height);
}
void tn_rename_sprite(HSQUIRRELVM vm, SQInteger index, const char *name) {
    for (auto tag : {&spriteTag, &renderTargetTag, &maskTag}) {
        SQUserPointer pointer = nullptr;
        if (SQ_SUCCEEDED(sq_getinstanceup(vm, index, &pointer, tag)) && pointer) { static_cast<Sprite *>(pointer)->name = name; return; }
    }
}
void tn_describe_sprites(HSQUIRRELVM vm, std::string &out) {
    char line[576]; int index = 0;
    for (auto pointer : tn_sprites(vm)) {
        auto &s = *static_cast<Sprite *>(pointer);
        snprintf(line, sizeof(line), "sprite %d x=%.1f y=%.1f w=%.1f h=%.1f sx=%.2f sy=%.2f a=%.2f pri=%d erased=%d img=%d [%s]",
            index++, s.x, s.y, s.width, s.height, s.scaleX, s.scaleY, s.alpha, s.priority, (int)s.erased, s.image ? 1 : 0, s.name.c_str());
        out += line;
        // Extra facts go before the name so tools that match on the trailing [name] keep working.
        std::string extra;
        if (s.target) extra += s.capture ? " capture" : " surface";
        if (!s.surface.empty()) extra += " on=" + s.surface;
        if (!s.clipSource.empty()) extra += " clip=" + s.clipSource;
        if (!s.linkParent.empty()) extra += " link=" + s.linkParent;
        if (s.pivotX != 0 || s.pivotY != 0) { char pivot[48]; snprintf(pivot, sizeof(pivot), " pivot=%g,%g", s.pivotX, s.pivotY); extra += pivot; }
        if (s.mask) extra += " mask";
        if (!s.maskName.empty()) extra += " masked=" + s.maskName;
        if (s.shade.value[0] > 0) { char power[32]; snprintf(power, sizeof(power), " shade=%.2f/%g", s.shade.value[0], s.shadeLevel); extra += power; }
        if (s.wipe.value[0] < 1) { char level[32]; snprintf(level, sizeof(level), " wipe=%.2f", s.wipe.value[0]); extra += level; }
        if (!extra.empty()) out.insert(out.size() - s.name.size() - 2, extra.substr(1) + " ");
        out += "\n";
    }
}
CGImageRef tn_copy_effect_texture(HSQUIRRELVM vm,const char *name){if(!name||!*name)return nullptr;for(auto p:tn_sprites(vm)){auto &s=*static_cast<Sprite *>(p);if(s.name==name)return s.image?CGImageRetain(s.image):gradientImage(s.colors);}return strchr(name,'/')?tn_resource_image(vm,name):nullptr;}
bool tn_link_transform(HSQUIRRELVM vm,const char *name,CGAffineTransform *transform){for(auto p:tn_sprites(vm)){auto &s=*static_cast<Sprite *>(p);if(s.name==name){*transform=worldTransform(vm,s);return true;}}return false;}
bool tn_surface_exists(HSQUIRRELVM vm,const char *name){for(auto p:tn_sprites(vm)){auto &s=*static_cast<Sprite *>(p);if(s.target&&!s.capture&&s.name==name)return true;}return false;}

bool tn_sprite_visual_state(HSQUIRRELVM vm,SQInteger index,TNVisualState &a){
    SQUserPointer p=nullptr;for(auto tag:{&spriteTag,&renderTargetTag,&maskTag}){SQUserPointer candidate=nullptr;if(SQ_SUCCEEDED(sq_getinstanceup(vm,index,&candidate,tag))&&candidate){p=candidate;break;}}
    if(!p)return false;auto &s=*static_cast<Sprite *>(p);a.native();
    int blend=int(s.blend);a.fields(s.name,s.width,s.height,s.x,s.y,s.z,s.alpha,s.scaleX,s.scaleY,s.timeScale,s.pivotX,s.pivotY,s.priority,blend,s.blendMode,s.erased,s.filtering,s.target,s.capture,s.captureActive,s.mask,s.diffuseOnly,s.delayRendering,s.copyTarget,s.customShader,s.customParameters,s.maskName,s.surface,s.linkParent,s.clipSource,s.clipX,s.clipY);
    s.blend=CGBlendMode(blend);a.fields(s.fadeFrom,s.fadeTarget,s.fadeDuration,s.fadeElapsed,s.fadeTempo,s.moveFromX,s.moveFromY,s.moveFromZ,s.moveTargetX,s.moveTargetY,s.moveTargetZ,s.moveDuration,s.moveElapsed,s.moveTempo,s.scaleFromX,s.scaleFromY,s.scaleTargetX,s.scaleTargetY,s.scaleDuration,s.scaleElapsed,s.scaleTempo);
    a.fields(s.colors,s.colorTracks,s.rotation,s.scroll,s.vertexMoves,s.wipe,s.wipeSoftness,s.wipeFile,s.shade,s.sepia,s.negaposi,s.mono,s.shadeLevel,s.shadeDensity,s.monoCb,s.monoCr,s.effects,s.camera,s.cameraDepth,s.cameraFov,s.hasCamera,s.centerX,s.centerY,s.hasCenter);
    if(a.revision>=2)a.fields(s.spatial3D,s.shakeInterpolation,s.shakeBeatTempo);
    a.fields(s.shakeFrom,s.shakeTo,s.shakePeriod,s.shakeDuration,s.shakeElapsed,s.shakeX,s.shakeY,s.shakeTempo,s.shakeBeat,s.shakeRandom,s.shakeSeed,s.splitRows,s.splitColumns,s.splitLink,s.splitSeed,s.splitRegular,s.splitProgress,s.trailMax,s.trailAlpha,s.trailLatency,s.trailClock,s.trailBehind);
    uint32_t count=uint32_t(s.splitActions.size());a.field(count);if(count>64)throw std::runtime_error("Split action state limit exceeded");if(a.loading)s.splitActions.resize(count);for(auto &action:s.splitActions)a.field(action.values);
    count=uint32_t(s.bezier.size());a.field(count);if(count>1024)throw std::runtime_error("Bezier state limit exceeded");if(a.loading)s.bezier.resize(count);for(auto &point:s.bezier){a.fields(point.x,point.y);if(a.revision>=2)a.field(point.z);else point.z=0;}a.fields(s.bezDuration,s.bezElapsed,s.bezTempo);
    if(s.width<0||s.width>16384||s.height<0||s.height>16384||s.width*s.height>64*1024*1024||s.splitRows<1||s.splitColumns<1||int64_t(s.splitRows)*s.splitColumns>4096||s.blendMode<0||s.blendMode>20||s.trailMax<0||s.trailMax>64||blend<0||blend>kCGBlendModePlusLighter)throw std::runtime_error("Invalid sprite visual state");
    a.image(s.image);
    CGImageRef rule=nullptr;
    if(!a.loading&&!s.wipeRule.empty()){auto space=CGColorSpaceCreateDeviceGray();auto bitmap=CGBitmapContextCreate(s.wipeRule.data(),s.wipeWidth,s.wipeHeight,8,s.wipeWidth,space,kCGImageAlphaNone);CGColorSpaceRelease(space);rule=CGBitmapContextCreateImage(bitmap);CGContextRelease(bitmap);}
    a.image(rule);if(a.loading){s.wipeRule.clear();s.wipeWidth=s.wipeHeight=0;if(rule){s.wipeWidth=CGImageGetWidth(rule);s.wipeHeight=CGImageGetHeight(rule);s.wipeRule.resize(s.wipeWidth*s.wipeHeight);auto space=CGColorSpaceCreateDeviceGray();auto bitmap=CGBitmapContextCreate(s.wipeRule.data(),s.wipeWidth,s.wipeHeight,8,s.wipeWidth,space,kCGImageAlphaNone);CGColorSpaceRelease(space);CGContextDrawImage(bitmap,CGRectMake(0,0,s.wipeWidth,s.wipeHeight),rule);CGContextRelease(bitmap);}}if(rule)CGImageRelease(rule);
    if(a.loading){if(s.shaded){CGImageRelease(s.shaded);s.shaded=nullptr;}if(s.effected){CGImageRelease(s.effected);s.effected=nullptr;}for(auto &t:s.trails)CGImageRelease(t.image);s.trails.clear();}
    count=uint32_t(s.trails.size());a.field(count);if(count>64)throw std::runtime_error("Trail state limit exceeded");
    for(uint32_t i=0;i<count;++i){CGImageRef image=a.loading?nullptr:s.trails[i].image;CGAffineTransform t=a.loading?CGAffineTransformIdentity:s.trails[i].transform;a.fields(t.a,t.b,t.c,t.d,t.tx,t.ty);a.image(image);if(a.loading)s.trails.push_back({image,t});}

    return true;
}
