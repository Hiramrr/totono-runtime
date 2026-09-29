#include <squirrel.h>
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
namespace {
char spriteTag;
char renderTargetTag;
char maskTag;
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
    CGBlendMode blend = kCGBlendModeNormal;
    bool erased = false;
    bool captureActive = false;
    bool filtering = true;
    bool target = false;
    bool mask = false;
    bool diffuseOnly = false;
    bool delayRendering = false;
    std::string copyTarget;
    std::string surface;
    std::string linkParent;
    std::string camera;
    double cameraDepth = 0, cameraFov = 0;
    bool hasCamera = false;
    struct BezPoint { double x, y; };
    std::vector<BezPoint> bezier;
    double bezDuration = 0, bezElapsed = 0;
    int bezTempo = 0;
    std::array<std::array<double, 3>, 4> colors {{{{1,1,1}},{{1,1,1}},{{1,1,1}},{{1,1,1}}}};
    CGImageRef image = nullptr;
    ~Sprite() { registry->erase(std::remove(registry->begin(), registry->end(), this), registry->end()); if (image) CGImageRelease(image); }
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
void args(HSQUIRRELVM vm, int n) { if (sq_gettop(vm) != n + 1) throw std::runtime_error("Wrong SQSprite argument count"); }
double number(HSQUIRRELVM vm, int n) {
    SQFloat value;
    if ((sq_gettype(vm, n) != OT_FLOAT && sq_gettype(vm, n) != OT_INTEGER) || SQ_FAILED(sq_getfloat(vm, n, &value)) || !std::isfinite(value)) throw std::runtime_error("Expected finite sprite number");
    return value;
}
void immediate(HSQUIRRELVM vm, int n) { if (number(vm,n) != 0 || number(vm,n+1) != 0) throw std::runtime_error("Timed sprite color actions are not implemented"); }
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
    s.width=w; s.height=h; s.colors.fill(color); sq_pushinteger(vm,0); return 1;
}
SQInteger create(HSQUIRRELVM vm) {
    args(vm,5); const char *path=nullptr;
    if(SQ_FAILED(sq_getstring(vm,2,&path)) || strlen(path)!=(size_t)sq_getsize(vm,2)) throw std::runtime_error("Invalid image path");
    auto x=number(vm,3),y=number(vm,4),w=number(vm,5),h=number(vm,6);
    if(x==-1)x=0;if(y==-1)y=0;if(w==-1)w=0;if(h==-1)h=0;
    if(x<0||y<0||w<0||h<0) throw std::runtime_error("Invalid sprite source rectangle");
    auto bytes=tn_load_resource(vm,path); auto data=CFDataCreate(nullptr,bytes.data(),bytes.size());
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
    auto &s=sprite(vm); if(s.image) CGImageRelease(s.image); s.image=crop; s.width=w; s.height=h;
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
    sq_pushinteger(vm,0);return 1;
}
SQInteger setColor(HSQUIRRELVM vm) {
    args(vm,6); auto i=number(vm,2); immediate(vm,6);
    if(i!=floor(i)||i < -1||i>3) throw std::runtime_error("Invalid sprite vertex");
    std::array<double,3> color {{number(vm,3),number(vm,4),number(vm,5)}};
    for(auto v:color) if(v<0||v>1) throw std::runtime_error("Sprite color outside 0...1");
    if(i<0) sprite(vm).colors.fill(color); else sprite(vm).colors[i]=color; return 0;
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
    args(vm,1); auto mode=number(vm,2); CGBlendMode value;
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
    else if(mode==19)value=kCGBlendModeDifference;
    else if(mode==20)value=kCGBlendModeExclusion;
    // ponytail: SUB (3) has no CG equivalent; Darken never lightens, like a clamped subtract.
    else if(mode==3)value=kCGBlendModeDarken;
    else throw std::runtime_error("Unsupported sprite blend mode " + std::to_string(mode));
    sprite(vm).blend=value; return 0;
}
SQInteger timeScale(HSQUIRRELVM vm) { args(vm,1); auto v=number(vm,2); if(v<0) throw std::runtime_error("Negative sprite timescale"); sprite(vm).timeScale=v; return 0; }
SQInteger actionCompatibleMode(HSQUIRRELVM vm) { args(vm,1); auto v=number(vm,2); if(v!=floor(v)||v<0||v>1) throw std::runtime_error("Invalid sprite action compatibility mode"); sprite(vm).actionCompatibleMode=v; return 0; }
SQInteger fade(HSQUIRRELVM vm) {
    args(vm,3);auto value=number(vm,2),duration=number(vm,3);auto curve=tempo(vm,4);    if(value<0||value>10||duration<0||duration>86400000)throw std::runtime_error("Invalid fade or unsupported tempo");
    auto &s=sprite(vm);s.fadeFrom=s.alpha;s.fadeTarget=value;s.fadeDuration=duration;s.fadeElapsed=0;s.fadeTempo=curve;
    if(duration==0)s.alpha=value;return 0;
}
// These action types currently accept only immediate operations, or reject their setters.
SQInteger inactive(HSQUIRRELVM vm) {args(vm,0);sprite(vm);sq_pushbool(vm,SQFalse);return 1;}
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
    auto &s=sprite(vm);s.moveFromX=s.x;s.moveFromY=s.y;s.moveFromZ=s.z;s.moveTargetX=x;s.moveTargetY=y;s.moveTargetZ=z;s.moveDuration=duration;s.moveElapsed=0;s.moveTempo=curve;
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
    sprite(vm); auto time = number(vm, 6);
    int curve = 0;
    if (sq_gettype(vm, 7) != OT_NULL) { auto v = number(vm, 7); if (v != std::floor(v) || v < 0 || v > 60) throw std::runtime_error("Invalid transition tempo"); curve = (int)v; }
    if (time < 0 || time > 86400000) throw std::runtime_error("Invalid transition time");
    (void)curve;
    // ponytail: wipe mask ignored, instant cut; isTransitioning stays false. Needs shader/mask support for the real effect.
    return 0;
}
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
    s.width = w; s.height = h;
    sq_pushinteger(vm,0); return 1;
}
SQInteger rtDelay(HSQUIRRELVM vm) {
    args(vm,1); auto value = number(vm,2);
    if (value != 0 && value != 1) throw std::runtime_error("Invalid delay rendering flag");
    sprite(vm).delayRendering = (value == 1); return 0;
}
SQInteger rtEffect(HSQUIRRELVM vm) {
    args(vm,2); auto path = stringArg(vm,2);
    if (!*path || sq_getsize(vm,2) > 4096) throw std::runtime_error("Invalid custom effect path");
    // ponytail: Direct3D custom shaders need Metal equivalents; the target stays unfiltered.
    return 0;
}
SQInteger rtEffectParam(HSQUIRRELVM vm) { args(vm,1); sprite(vm); return 0; }
SQInteger setSurface(HSQUIRRELVM vm) {
    args(vm,1); auto name = std::string(stringArg(vm,2));
    if (name.size() > 4096) throw std::runtime_error("Invalid surface name");
    sprite(vm).surface = name;
    // ponytail: linked surfaces need copy support; the sprite keeps its own image until then.
    return 0;
}
void bezierSample(Sprite &s) {
    if (s.bezier.empty() || s.bezDuration <= 0) return;
    double t = tempoProgress(s.bezTempo, std::min(1.0, s.bezElapsed / s.bezDuration));
    double seg = t * (s.bezier.size() - 1);
    size_t i = std::min(s.bezier.size() - 1, (size_t)seg);
    if (i + 1 >= s.bezier.size()) { s.x = s.bezier.back().x; s.y = s.bezier.back().y; return; }
    double f = seg - i;
    s.x = s.bezier[i].x + (s.bezier[i + 1].x - s.bezier[i].x) * f;
    s.y = s.bezier[i].y + (s.bezier[i + 1].y - s.bezier[i].y) * f;
}
SQInteger setBezier(HSQUIRRELVM vm) {
    if (sq_gettop(vm) != 3 && sq_gettop(vm) != 4) throw std::runtime_error("SQSprite.setBezier expects x, y and an optional z");
    auto x = number(vm, 2), y = number(vm, 3);
    if (sq_gettop(vm) == 4) number(vm, 4);
    auto &s = sprite(vm);
    if (s.bezier.size() >= 1024) throw std::runtime_error("Bezier point limit reached");
    s.bezier.push_back({x, y}); return 0;
}
SQInteger beginBezier(HSQUIRRELVM vm) {
    args(vm, 2);
    auto duration = number(vm, 2);
    if (duration < 0 || duration > 86400000) throw std::runtime_error("Invalid bezier duration");
    auto &s = sprite(vm); auto curve = tempo(vm, 3);
    s.bezDuration = duration; s.bezElapsed = 0; s.bezTempo = curve;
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
    auto bytes = tn_load_resource(vm,path);
    auto &st = sprite(vm);
    if (st.image) { CGImageRelease(st.image); st.image = nullptr; }
    st.width = 0; st.height = 0;
    // ponytail: WMV3/WMAv2 need an FFmpeg backend; the movie validates and instantly completes until then.
    sq_pushinteger(vm,0); return 1;
}
SQInteger moviePlay(HSQUIRRELVM vm) {
    args(vm,1); auto loop = number(vm,2);
    if (loop != floor(loop) || loop < -2147483648.0 || loop > 2147483647.0) throw std::runtime_error("Invalid movie loop flag");
    sprite(vm); return 0;
}
SQInteger movieHalt(HSQUIRRELVM vm) { args(vm,0); sprite(vm); return 0; }
SQInteger movieLoop(HSQUIRRELVM vm) {
    args(vm,1); auto value = number(vm,2);
    if (value != floor(value) || value < -2147483648.0 || value > 2147483647.0) throw std::runtime_error("Invalid movie loop flag");
    sprite(vm); return 0;
}
SQInteger movieVolume(HSQUIRRELVM vm) {
    args(vm,3);
    auto value = number(vm,2), duration = number(vm,3);
    if (!std::isfinite(value) || value < 0 || value > 1000 || duration < 0 || duration > 86400000) throw std::runtime_error("Invalid movie volume");
    auto curve = tempo(vm,4);
    (void)curve; sprite(vm);
    // ponytail: no audible movie track exists yet; values are validated and dropped.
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
    sprite(vm).copyTarget = name;
    // ponytail: stencil compositing is not implemented; masked sprites render unmasked.
    return 0;
}
SQInteger effectDrop(HSQUIRRELVM vm) {
    // ponytail: pixel-shader effects need Metal equivalents; validated calls are dropped.
    for (SQInteger i = 2; i <= sq_gettop(vm) && i <= 9; ++i) {
        auto kind = sq_gettype(vm, i);
        if (kind == OT_INTEGER || kind == OT_FLOAT) {
            SQFloat value; if (SQ_FAILED(sq_getfloat(vm, i, &value)) || !std::isfinite(value)) throw std::runtime_error("Nonfinite effect argument");
        } else if (kind == OT_STRING) {
            const SQChar *text = nullptr;
            if (SQ_FAILED(sq_getstring(vm, i, &text)) || strlen(text) != (size_t)sq_getsize(vm, i) || sq_getsize(vm, i) > 4096) throw std::runtime_error("Invalid effect string");
        } else if (kind != OT_BOOL && kind != OT_NULL) throw std::runtime_error("Unsupported effect argument");
    }
    if (sq_gettop(vm) > 9) throw std::runtime_error("Too many effect arguments");
    sprite(vm); return 0;
}
SQInteger effectInt(HSQUIRRELVM vm) { args(vm,0); sprite(vm); sq_pushinteger(vm,0); return 1; }
SQInteger effectTimerSet(HSQUIRRELVM vm) {
    args(vm,1); auto value = number(vm,2);
    if (value != floor(value) || value < 0 || value > 86400000) throw std::runtime_error("Invalid effect timer");
    sprite(vm); return 0;
}
void effectResults(HSQUIRRELVM vm, std::initializer_list<double> values) {
    sprite(vm); sq_pushroottable(vm); int index = 1;
    for (auto value : values) {
        auto name = "SQMATH_RET_" + std::to_string(index++);
        sq_pushstring(vm, name.c_str(), -1); sq_pushfloat(vm, value); sq_newslot(vm, -3, SQFalse);
    }
    sq_pop(vm, 1);
}
SQInteger effectVec2(HSQUIRRELVM vm) { args(vm,0); effectResults(vm, {0, 0}); return 0; }
SQInteger effectColor(HSQUIRRELVM vm) { args(vm,0); effectResults(vm, {0, 0, 0, 0}); return 0; }
void vecXY(HSQUIRRELVM vm, int index, double &x, double &y) {
    auto kind = sq_gettype(vm, index);
    if (kind != OT_INSTANCE && kind != OT_TABLE) throw std::runtime_error("Expected shake vector");
    sq_pushstring(vm, "x", -1); sq_get(vm, index < 0 ? index - 1 : index);
    sq_pushstring(vm, "y", -1); sq_get(vm, index < 0 ? index - 1 : index);
    SQFloat vx, vy;
    if (SQ_FAILED(sq_getfloat(vm, -2, &vx)) || SQ_FAILED(sq_getfloat(vm, -1, &vy)) || !std::isfinite(vx) || !std::isfinite(vy)) { sq_pop(vm, 2); throw std::runtime_error("Invalid shake vector components"); }
    sq_pop(vm, 2); x = vx; y = vy;
}
SQInteger shakeDrop(HSQUIRRELVM vm) {
    if (sq_gettop(vm) != 8) throw std::runtime_error("Sprite shake expects two vectors and five integers");
    double x0, y0, x1, y1;
    vecXY(vm, 2, x0, y0); vecXY(vm, 3, x1, y1);
    for (int i = 4; i <= 8; ++i) {
        SQInteger v;
        if (sq_gettype(vm, i) != OT_INTEGER || SQ_FAILED(sq_getinteger(vm, i, &v))) throw std::runtime_error("Invalid shake parameter");
    }
    sprite(vm);
    // ponytail: screen shake needs sampled oscillation; instant keeps waits (isShaking=false) moving.
    return 0;
}
SQInteger rtCopyTarget(HSQUIRRELVM vm) {
    args(vm,1); sprite(vm).copyTarget = stringArg(vm,2);
    // ponytail: per-frame copies from named nuts need a script-nut registry lookup; blank until then.
    return 0;
}
SQInteger setFiltering(HSQUIRRELVM vm) {
    args(vm,1); auto value = number(vm,2);
    if (value != 0 && value != 1) throw std::runtime_error("Invalid texture filtering flag");
    sprite(vm).filtering = (value == 1); return 0;
}
// ponytail: single-level follow (child local + parent local); chains use the parent's local transform until ordered resolution exists.
void effectiveTransform(HSQUIRRELVM vm, Sprite &s, double &x, double &y, double &sx, double &sy) {
    x = s.x; y = s.y; sx = s.scaleX; sy = s.scaleY;
    if (s.linkParent.empty()) return;
    for (auto pointer : tn_sprites(vm)) {
        auto &parent = *static_cast<Sprite *>(pointer);
        if (&parent != &s && parent.name == s.linkParent) {
            x = parent.x + x; y = parent.y + y; sx = parent.scaleX * sx; sy = parent.scaleY * sy;
            return;
        }
    }
}
SQInteger setPivot(HSQUIRRELVM vm) { args(vm,2); auto &s=sprite(vm); s.pivotX=number(vm,2); s.pivotY=number(vm,3); return 0; }
SQInteger setCamera(HSQUIRRELVM vm) {
    args(vm,3);
    auto &s=sprite(vm);
    if (sq_gettype(vm,2)==OT_NULL) {
        auto depth=number(vm,3), fov=number(vm,4);
        s.hasCamera=false; s.camera.clear(); s.cameraDepth=depth; s.cameraFov=fov;
        // ponytail: 2D host has no 3D projection; the association is stored and rendering stays 2D.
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
bool hovered(HSQUIRRELVM vm, Sprite &s) {
    if (s.erased) return false;
    double sx, sy, ex, ey; effectiveTransform(vm, s, ex, ey, sx, sy);
    double x0 = ex, x1 = ex + s.width * sx, y0 = ey, y1 = ey + s.height * sy;
    if (x1 < x0) std::swap(x0, x1); if (y1 < y0) std::swap(y0, y1);
    if (x1 <= x0 || y1 <= y0) return false;
    auto mx = tn_mouse_x(vm), my = tn_mouse_y(vm);
    return mx >= x0 && mx < x1 && my >= y0 && my < y1;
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
SQInteger isPlaying(HSQUIRRELVM vm) { args(vm,0); sq_pushbool(vm,sprite(vm).captureActive);return 1; }
SQInteger isDeleted(HSQUIRRELVM vm) { args(vm,0); sq_pushbool(vm,sprite(vm).width==0||sprite(vm).height==0);return 1; }
SQInteger getErase(HSQUIRRELVM vm) { args(vm,0); sq_pushinteger(vm,sprite(vm).erased); return 1; }
template<int mode> SQInteger getVector(HSQUIRRELVM vm) {
    args(vm,0); auto &s=sprite(vm); double values[]={mode==0?s.x:mode==1?s.scaleX:s.width,mode==0?s.y:mode==1?s.scaleY:s.height,0};
    sq_pushroottable(vm);
    for(int i=0;i<(mode==0?3:2);++i) { auto name="SQMATH_RET_"+std::to_string(i+1); sq_pushstring(vm,name.c_str(),-1); sq_pushfloat(vm,values[i]); sq_newslot(vm,-3,SQFalse); }
    sq_pop(vm,1); return 0;
}
SQInteger getFade(HSQUIRRELVM vm) { args(vm,0); sq_pushfloat(vm,sprite(vm).alpha); return 1; }
template<SQFUNCTION function> SQInteger checked(HSQUIRRELVM vm) { try{return function(vm);} catch(const std::exception &e){return sq_throwerror(vm,e.what());} }
}
struct Method {const char *name; SQFUNCTION fn;};
    static const Method spriteMethods[]={{"constructor",checked<construct>},{"createScreen",checked<createScreen>},{"createColor",checked<createColor>},{"create",checked<create>},{"setColor",checked<setColor>},{"getColor",checked<getColor>},{"setBlendMode",checked<blend>},{"setPriority",checked<priority>},{"getPriority",checked<getPriority>},{"setTimeScale",checked<timeScale>},{"setActionCompatibleMode",checked<actionCompatibleMode>},{"isMoving",checked<isMoving>},{"isScaling",checked<isScaling>},{"isRotating",checked<inactive>},{"isTransitioning",checked<inactive>},{"isShaking",checked<inactive>},{"isFading",checked<isFading>},{"getFadeTimer",checked<fadeTimer>},{"setFadeTimer",checked<setFadeTimer>},{"fade",checked<fade>},{"getFade",checked<getFade>},{"getSize",checked<getVector<2>>},{"getMove",checked<getVector<0>>},{"getScale",checked<getVector<1>>},{"move",checked<move>},{"scale",checked<scale>},{"setErase",checked<erase>},{"getErase",checked<getErase>},{"transition",checked<transition>},{"isDeletedTexture",checked<isDeleted>},{"stop",checked<stop>},{"isPlaying",checked<isPlaying>},{"isOver",checked<isOver>},{"isDown",checked<isDown>},{"isUp",checked<isUp>},{"setTextureFiltering",checked<setFiltering>},{"setPivot",checked<setPivot>},{"link",checked<linkSprite>},{"setSurface",checked<setSurface>},{"setBezier",checked<setBezier>},{"beginBezier",checked<beginBezier>},{"resetBezier",checked<resetBezier>},{"getBezierTimer",checked<getBezierTimer>},{"setBezierTimer",checked<setBezierTimer>},{"createMovie",checked<createMovie>},{"play",checked<moviePlay>},{"pause",checked<movieHalt>},{"stop",checked<movieHalt>},{"setLoop",checked<movieLoop>},{"setVolume",checked<movieVolume>},{"setMask",checked<setMask>},{"setColorBalance",checked<effectDrop>},{"setColorHue",checked<effectDrop>},{"setColorSaturation",checked<effectDrop>},{"setColorBrightness",checked<effectDrop>},{"setColorGlow",checked<effectDrop>},{"setNegaposiPower",checked<effectDrop>},{"setMonochromePower",checked<effectDrop>},{"setSepiaPower",checked<effectDrop>},{"setShadingPower",checked<effectDrop>},{"setShadingParameter",checked<effectDrop>},{"setBlur",checked<effectDrop>},{"setRadialBlur",checked<effectDrop>},{"setDirectionalBlur",checked<effectDrop>},{"setColorLevel",checked<effectDrop>},{"setRipple",checked<effectDrop>},{"setRaster",checked<effectDrop>},{"setLens",checked<effectDrop>},{"setDither",checked<effectDrop>},{"setDisplacementMap",checked<effectDrop>},{"getColorHue",checked<effectInt>},{"getColorSaturation",checked<effectInt>},{"getColorBrightness",checked<effectInt>},{"getColorGlow",checked<effectInt>},{"getNegaposiPower",checked<effectInt>},{"getMonochromePower",checked<effectInt>},{"getMonochromeCb",checked<effectInt>},{"getMonochromeCr",checked<effectInt>},{"getSepiaPower",checked<effectInt>},{"getShadingPower",checked<effectInt>},{"getShadingLevel",checked<effectInt>},{"getShadingDensity",checked<effectInt>},{"getRadialBlurPower",checked<effectInt>},{"getDirectionalBlurPower",checked<effectInt>},{"getColorLevelMin",checked<effectInt>},{"getColorLevelMax",checked<effectInt>},{"getColorLevelPower",checked<effectInt>},{"getRipplePower",checked<effectInt>},{"getRippleFrequency",checked<effectInt>},{"getRippleSpeed",checked<effectInt>},{"getRipplePhase",checked<effectInt>},{"getRasterRotate",checked<effectInt>},{"getRasterPower",checked<effectInt>},{"getRasterFrequency",checked<effectInt>},{"getRasterSpeed",checked<effectInt>},{"getRasterPhase",checked<effectInt>},{"getLensPower",checked<effectInt>},{"getLensRadius",checked<effectInt>},{"getColorBalance",checked<effectColor>},{"getRadialBlurCenter",checked<effectVec2>},{"getDirectionalBlurDirection",checked<effectVec2>},{"getRippleCenter",checked<effectVec2>},{"getLensCenter",checked<effectVec2>},{"getColorBalanceTimer",checked<effectInt>},{"setColorBalanceTimer",checked<effectTimerSet>},{"getColorHueTimer",checked<effectInt>},{"setColorHueTimer",checked<effectTimerSet>},{"getColorSaturationTimer",checked<effectInt>},{"setColorSaturationTimer",checked<effectTimerSet>},{"getColorBrightnessTimer",checked<effectInt>},{"setColorBrightnessTimer",checked<effectTimerSet>},{"getColorGlowTimer",checked<effectInt>},{"setColorGlowTimer",checked<effectTimerSet>},{"getNegaposiPowerTimer",checked<effectInt>},{"setNegaposiPowerTimer",checked<effectTimerSet>},{"getMonochromePowerTimer",checked<effectInt>},{"setMonochromePowerTimer",checked<effectTimerSet>},{"getSepiaPowerTimer",checked<effectInt>},{"setSepiaPowerTimer",checked<effectTimerSet>},{"getShadingPowerTimer",checked<effectInt>},{"setShadingPowerTimer",checked<effectTimerSet>},{"getRadialBlurTimer",checked<effectInt>},{"setRadialBlurTimer",checked<effectTimerSet>},{"getDirectionalBlurTimer",checked<effectInt>},{"setDirectionalBlurTimer",checked<effectTimerSet>},{"getColorLevelTimer",checked<effectInt>},{"setColorLevelTimer",checked<effectTimerSet>},{"getRippleTimer",checked<effectInt>},{"setRippleTimer",checked<effectTimerSet>},{"getRasterTimer",checked<effectInt>},{"setRasterTimer",checked<effectTimerSet>},{"getLensTimer",checked<effectInt>},{"setLensTimer",checked<effectTimerSet>},{"setRipplePhase",checked<effectDrop>},{"setRasterPhase",checked<effectDrop>},{"shake",checked<shakeDrop>},{"randomShake",checked<shakeDrop>},{"saveImage",checked<saveImage>},{"setCamera",checked<setCamera>},{"move3D",checked<move3D>}};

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
    list.push_back({"serialize",fbTrue});list.push_back({"deserialize",fbTrue});list.push_back({"getTransitionFilename",fbString});list.push_back({"isPaused",fbFalse});list.push_back({"getUVOffset",fbVec2});
    list.push_back({"getFontFileList",fbList});list.push_back({"getParticleFileList",fbList});list.push_back({"getTextureFileList",fbList});list.push_back({"getSoundGroupList",fbList});
    for(auto &m:list){
        sq_pushstring(vm,m.name,-1);
        if(SQ_SUCCEEDED(sq_get(vm,-2))){sq_pop(vm,1);continue;}
        sq_pushstring(vm,m.name,-1);sq_newclosure(vm,m.fn,0);sq_newslot(vm,-3,SQFalse);
    }
}
void tn_register_sprite(HSQUIRRELVM vm) {
    sq_pushroottable(vm); sq_pushstring(vm,"SQSprite",-1); sq_newclass(vm,SQFalse); sq_settypetag(vm,-1,&spriteTag);
    for(auto m:spriteMethods){sq_pushstring(vm,m.name,-1);sq_newclosure(vm,m.fn,0);sq_newslot(vm,-3,SQFalse);}
    tn_add_state_fallbacks(vm);
    sq_newslot(vm,-3,SQFalse);
    sq_pop(vm,1);
}
void tn_register_mask(HSQUIRRELVM vm) {
    sq_pushroottable(vm); sq_pushstring(vm,"SQSpriteMask",-1); sq_newclass(vm,SQFalse); sq_settypetag(vm,-1,&maskTag);
    for(auto m:spriteMethods){if(!strcmp(m.name,"constructor"))continue;sq_pushstring(vm,m.name,-1);sq_newclosure(vm,m.fn,0);sq_newslot(vm,-3,SQFalse);}
    struct Method {const char *name; SQFUNCTION fn;};
    const Method methods[]={{"constructor",checked<maskConstruct>},{"setDiffuseOnly",checked<setDiffuseOnly>}};
    for(auto m:methods){sq_pushstring(vm,m.name,-1);sq_newclosure(vm,m.fn,0);sq_newslot(vm,-3,SQFalse);}
    tn_add_state_fallbacks(vm);
    sq_newslot(vm,-3,SQFalse);
    sq_pop(vm,1);
}
void tn_register_render_target(HSQUIRRELVM vm) {
    sq_pushroottable(vm); sq_pushstring(vm,"SQSpriteRenderTarget",-1); sq_newclass(vm,SQFalse); sq_settypetag(vm,-1,&renderTargetTag);
    for(auto m:spriteMethods){if(!strcmp(m.name,"constructor"))continue;sq_pushstring(vm,m.name,-1);sq_newclosure(vm,m.fn,0);sq_newslot(vm,-3,SQFalse);}
    struct Method {const char *name; SQFUNCTION fn;};
    const Method methods[]={{"constructor",checked<rtConstruct>},{"create",checked<rtCreate>},{"setDelayRendering",checked<rtDelay>},{"createCustomEffect",checked<rtEffect>},{"setCustomEffectParameter",checked<rtEffectParam>},{"setCopyTarget",checked<rtCopyTarget>},{"isCaptureEnabled",checked<isPlaying>},{"isPlaying",checked<isPlaying>},{"saveImage",checked<saveImage>}};
    for(auto m:methods){sq_pushstring(vm,m.name,-1);sq_newclosure(vm,m.fn,0);sq_newslot(vm,-3,SQFalse);}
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
        if(s.scaleElapsed<s.scaleDuration) {
            s.scaleElapsed=std::min(s.scaleDuration,s.scaleElapsed+seconds*1000*s.timeScale);
            auto progress=tempoProgress(s.scaleTempo,s.scaleElapsed/s.scaleDuration);
            s.scaleX=s.scaleFromX+(s.scaleTargetX-s.scaleFromX)*progress;s.scaleY=s.scaleFromY+(s.scaleTargetY-s.scaleFromY)*progress;
        }
    }
}
CGImageRef tn_render_sprites(HSQUIRRELVM vm, int width, int height) {
    if(width<=0||height<=0||width>8192||height>8192) throw std::runtime_error("Invalid render size");
    auto registry=tn_sprites(vm);
    std::stable_sort(registry.begin(),registry.end(),[](void *a,void *b){return static_cast<Sprite *>(a)->priority<static_cast<Sprite *>(b)->priority;});
    for(auto p:registry) { auto &s=*static_cast<Sprite *>(p); if(s.erased) continue; if(s.image&&s.colors[0]!=std::array<double,3>{{1,1,1}}) throw std::runtime_error("Sprite image tint is not rendered yet"); for(auto c:s.colors) if(c!=s.colors[0]) throw std::runtime_error("Per-vertex color gradients are not rendered yet"); }
    auto space=CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    auto context=CGBitmapContextCreate(nullptr,width,height,8,0,space,kCGImageAlphaPremultipliedLast); CGColorSpaceRelease(space);
    if(!context) throw std::runtime_error("Cannot allocate sprite render target");
    // Use top-left game coordinates while keeping the returned CGImage upright.
    CGContextTranslateCTM(context,0,height); CGContextScaleCTM(context,1,-1);
    // CCommandAction already resolves Center/Middle to top-left coordinates.
    for(auto p:registry) {
        auto &s=*static_cast<Sprite *>(p); if(s.erased||s.width==0||s.height==0)continue;
        double ex, ey, esx, esy; effectiveTransform(vm, s, ex, ey, esx, esy);
        double alpha = s.alpha < 0 ? 0 : s.alpha > 1 ? 1 : s.alpha;
        CGContextSaveGState(context); CGContextSetAlpha(context,alpha); CGContextSetBlendMode(context,s.blend); CGContextTranslateCTM(context,ex,ey); CGContextScaleCTM(context,esx,esy);
        auto rect=CGRectMake(0,0,s.width,s.height);
        if(s.image&&!s.mask){CGContextSetInterpolationQuality(context,s.filtering?kCGInterpolationMedium:kCGInterpolationNone);CGContextTranslateCTM(context,0,s.height);CGContextScaleCTM(context,1,-1);CGContextDrawImage(context,rect,s.image);}
        else if(!s.target&&!s.mask){auto c=s.colors[0];CGContextSetRGBFillColor(context,c[0],c[1],c[2],1);CGContextFillRect(context,rect);}
        CGContextRestoreGState(context);
    }
    auto image=CGBitmapContextCreateImage(context); CGContextRelease(context); return image;
}
void tn_describe_sprites(HSQUIRRELVM vm, std::string &out) {
    char line[576]; int index = 0;
    for (auto pointer : tn_sprites(vm)) {
        auto &s = *static_cast<Sprite *>(pointer);
        snprintf(line, sizeof(line), "sprite %d x=%.1f y=%.1f w=%.1f h=%.1f sx=%.2f sy=%.2f a=%.2f pri=%d erased=%d img=%d [%s]\n",
            index++, s.x, s.y, s.width, s.height, s.scaleX, s.scaleY, s.alpha, s.priority, (int)s.erased, s.image ? 1 : 0, s.name.c_str());
        out += line;
    }
}
