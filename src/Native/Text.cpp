#include <squirrel.h>
#include "VisualState.h"
#include <CoreGraphics/CoreGraphics.h>
#include <CoreText/CoreText.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <string>
#include <vector>

std::vector<void *> &tn_texts(HSQUIRRELVM vm);
CGImageRef tn_mask_coverage(HSQUIRRELVM vm, const char *name, int width, int height);
CTFontRef tn_copy_font(HSQUIRRELVM vm, const char *alias, bool &antialias);
int tn_screen_width(HSQUIRRELVM vm);
int tn_screen_height(HSQUIRRELVM vm);

namespace {
char textTag;
struct Text {
    std::vector<void *> *registry;
    std::string tag, value, font;
    double x = 0, y = 0, width = 0, height = 0, alpha = 1, timeScale = 1;
    double scaleX = 1, scaleY = 1, rotX = 0, rotY = 0, rotZ = 0;
    double centerX = 0, centerY = 0, pivotX = 0, pivotY = 0;
    int originX = 0, originY = 0, blend = 1;
    double fadeFrom = 1, fadeTarget = 1, fadeDuration = 0, fadeElapsed = 0;
    int fadeTempo = 0;
    double moveFromX = 0, moveFromY = 0, moveTargetX = 0, moveTargetY = 0, moveDuration = 0, moveElapsed = 0;
    int moveTempo = 0;
    double scaleFromX = 1, scaleFromY = 1, scaleTargetX = 1, scaleTargetY = 1, scaleDuration = 0, scaleElapsed = 0;
    int scaleTempo = 0;
    double rotFrom[3] = {0, 0, 0}, rotTarget[3] = {0, 0, 0}, rotDuration = 0, rotElapsed = 0;
    int rotTempo = 0;
    std::vector<std::pair<double, double>> path;
    double pathDuration = 0, pathElapsed = 0;
    int pathTempo = 0;
    std::string link;
    // Name of the sprite mask (a window, usually) that clips this text.
    std::string mask;
    double typingSpeed = 0, minTypingTime = 0, maxTypingTime = 0, typingThreshold = 0, typingTimer = 0;
    // Progressive writing: everything from byte typeFrom on appears over typeTotal seconds.
    bool typing = false;
    size_t typeFrom = 0;
    double typeTotal = 0;
    int type = 0, priority = 0, rowSpace = 0, pitchSpace = 0;
    bool erased = false, antialias = true;
    std::array<std::array<double, 3>, 6> colors {{{{1,1,1}},{{1,1,1}},{{1,1,1}},{{1,1,1}},{{1,1,1}},{{1,1,1}}}};
    CTFontRef face = nullptr,rubyFace=nullptr;
    std::string rubyFont,surface;
    double rubyOffset=0,rubyMargin=1,rubyAlpha=1;
    TNEffects effects;CGImageRef raster=nullptr;std::vector<uint8_t> rasterKey;
    std::array<TNTrack,6> colorTracks,shadowTracks;
    std::array<std::array<double,3>,6> shadowColors;
    struct CharacterColor { int start,slot; TNTrack color; };
    std::vector<CharacterColor> characterColors,rubyColors;
    TNTrack wipe,shakePower; std::string wipeFile; CGImageRef wipeImage=nullptr;
    double wipeSoftness=0,shakePeriod=17,shakeEnd[2]={0,0}; bool randomShake=false,filtering=true;int shakeInterpolation=0,shakeBeatTempo=0;
    double shadowX=0,shadowY=0,shadowBlur=0,shadowAlpha=0,shadowExponent=1;int shadowType=0;
    int trailMax=0;double trailAlpha=0,trailLatency=0,trailClock=0;bool trailBehind=true;
    struct Trail {CGImageRef image;CGAffineTransform transform;};std::vector<Trail> trails;
    Text(){for(auto &t:colorTracks)t.value={{1,1,1}};for(auto &c:shadowColors)c={{0,0,0}};wipe.value={{1,0,0}};}
    ~Text() {
        registry->erase(std::remove(registry->begin(), registry->end(), this), registry->end());
        if(raster)CGImageRelease(raster);
        if (face) CFRelease(face);if(rubyFace)CFRelease(rubyFace);if(wipeImage)CGImageRelease(wipeImage);for(auto &t:trails)CGImageRelease(t.image);
    }
};

SQInteger release(SQUserPointer pointer, SQInteger) { delete static_cast<Text *>(pointer); return 0; }
Text &text(HSQUIRRELVM vm) {
    SQUserPointer pointer = nullptr;
    if (SQ_FAILED(sq_getinstanceup(vm, 1, &pointer, &textTag)) || !pointer) throw std::runtime_error("Invalid SQText instance");
    return *static_cast<Text *>(pointer);
}
void args(HSQUIRRELVM vm, int count) { if (sq_gettop(vm) != count + 1) throw std::runtime_error("Wrong SQText argument count"); }
double number(HSQUIRRELVM vm, int index) {
    SQFloat value;
    if ((sq_gettype(vm, index) != OT_FLOAT && sq_gettype(vm, index) != OT_INTEGER) || SQ_FAILED(sq_getfloat(vm, index, &value)) || !std::isfinite(value))
        throw std::runtime_error("Expected finite text number");
    return value;
}
int integer(HSQUIRRELVM vm, int index) {
    auto value = number(vm, index);
    if (value != std::floor(value) || value < -2147483648.0 || value > 2147483647.0) throw std::runtime_error("Expected 32-bit text integer");
    return value;
}
const char *string(HSQUIRRELVM vm, int index) {
    const char *value = nullptr;
    if (SQ_FAILED(sq_getstring(vm, index, &value)) || std::strlen(value) != size_t(sq_getsize(vm, index))) throw std::runtime_error("Expected text string without NUL");
    return value;
}
void immediate(HSQUIRRELVM vm, int index) {
    auto duration = number(vm, index);
    if (duration < 0 || duration > 86400000) throw std::runtime_error("Invalid text action duration");
    if (sq_gettype(vm, index + 1) != OT_NULL) { auto tempo = integer(vm, index + 1); if (tempo < 0 || tempo > 60) throw std::runtime_error("Invalid text action tempo"); }
}
// ponytail: same Axl/Dxl 0...60 easing approximation as sprites; exact curves need an engine capture.
double tempoProgress(int tempo, double p) {
    if (tempo == 0 || tempo == 4) return p;
    if (tempo & 1) return p * p;
    return 1 - (1 - p) * (1 - p);
}
int tempo(HSQUIRRELVM vm, int index) {
    auto value = number(vm, index);
    if (value != std::floor(value) || value < 0 || value > 60) throw std::runtime_error("Invalid text tempo");
    return (int)value;
}
void results(HSQUIRRELVM vm, std::initializer_list<double> values) {
    sq_pushroottable(vm); int index = 1;
    for (auto value : values) {
        auto name = "SQMATH_RET_" + std::to_string(index++);
        sq_pushstring(vm, name.c_str(), -1); sq_pushfloat(vm, value); sq_newslot(vm, -3, SQFalse);
    }
    sq_pop(vm, 1);
}
SQInteger construct(HSQUIRRELVM vm) {
    args(vm, 1); auto name = string(vm, 2);
    if (!*name || sq_getsize(vm, 2) > 256) throw std::runtime_error("Invalid text name");
    SQUserPointer pointer = nullptr;
    if (SQ_FAILED(sq_getinstanceup(vm, 1, &pointer, &textTag)) || pointer) throw std::runtime_error("Text already initialized");
    auto &registry = tn_texts(vm);
    if (registry.size() >= 1024) throw std::runtime_error("Text limit reached");
    auto value = new Text; value->registry = &registry; value->tag = name; registry.push_back(value);
    sq_setinstanceup(vm, 1, value); sq_setreleasehook(vm, 1, release); return 0;
}
SQInteger initialize(HSQUIRRELVM vm) { args(vm, 1); text(vm).type = integer(vm, 2); sq_pushinteger(vm, 0); return 1; }
SQInteger setFont(HSQUIRRELVM vm) {
    args(vm, 1); auto alias = string(vm, 2); auto &value = text(vm);
    bool antialias = true; auto face = tn_copy_font(vm, alias, antialias);
    if (value.face) CFRelease(value.face);
    value.face = face; value.font = alias; value.antialias = antialias; return 0;
}
SQInteger setRubyFont(HSQUIRRELVM vm) { args(vm,1);auto alias=string(vm,2);bool aa=true;auto face=tn_copy_font(vm,alias,aa);auto &v=text(vm);if(v.rubyFace)CFRelease(v.rubyFace);v.rubyFace=face;v.rubyFont=alias;return 0; }
SQInteger setShadow(HSQUIRRELVM vm) {args(vm,4);int type=integer(vm,2);auto gap=number(vm,3),power=number(vm,4),exponent=number(vm,5);if(type<0||type>15||std::abs(gap)>4096||power<0||power>1||exponent<0||exponent>128)throw std::runtime_error("Invalid text shadow: "+std::to_string(type)+","+std::to_string(gap)+","+std::to_string(power)+","+std::to_string(exponent));auto &v=text(vm);v.shadowX=v.shadowY=gap;v.shadowAlpha=power;v.shadowType=type;v.shadowExponent=exponent;return 0;}
SQInteger setShadowShading(HSQUIRRELVM vm) {args(vm,3);auto level=number(vm,2),power=number(vm,3),density=number(vm,4);if(level<0||level>16||power<0||density<0)throw std::runtime_error("Invalid shadow shading");text(vm).shadowBlur=std::min(128.0,level*power*density);return 0;}
SQInteger setColor(HSQUIRRELVM vm) {
    args(vm, 6); auto index = integer(vm, 2);
    if (index < -1 || index >= 6) throw std::runtime_error("Invalid text color index");
    std::array<double, 3> color {{number(vm, 3), number(vm, 4), number(vm, 5)}};
    for (auto channel : color) if (channel < 0 || channel > 1) throw std::runtime_error("Text color outside 0...1");
    immediate(vm, 6);
    auto &v=text(vm);double ms=number(vm,6);int curve=sq_gettype(vm,7)==OT_NULL?0:integer(vm,7);
    for(int i=0;i<6;++i)if(index<0||index==i){v.colorTracks[i].value=v.colors[i];v.colorTracks[i].set(color,ms,curve);v.colors[i]=v.colorTracks[i].value;}
    return 0;
}
SQInteger setShadowColor(HSQUIRRELVM vm) {
    args(vm,6);int index=integer(vm,2);if(index< -1||index>5)throw std::runtime_error("Invalid shadow colour index");std::array<double,3> color{{number(vm,3),number(vm,4),number(vm,5)}};for(auto c:color)if(c<0||c>1)throw std::runtime_error("Invalid shadow colour");immediate(vm,6);auto &v=text(vm);for(int i=0;i<6;++i)if(index<0||index==i){v.shadowTracks[i].value=v.shadowColors[i];v.shadowTracks[i].set(color,number(vm,6),sq_gettype(vm,7)==OT_NULL?0:integer(vm,7));v.shadowColors[i]=v.shadowTracks[i].value;}return 0;
}
SQInteger create(HSQUIRRELVM vm) { args(vm, 1); auto &value = text(vm); value.value = string(vm, 2);value.characterColors.clear();value.rubyColors.clear(); value.typing = false; value.typeFrom = 0; sq_pushinteger(vm, 0); return 1; }
// What is printed while nothing is being typed becomes the part the next beginType writes out.
SQInteger print(HSQUIRRELVM vm) { args(vm, 1); auto &value = text(vm); if (!value.typing) value.typeFrom = value.value.size(); value.value += string(vm, 2); return 0; }
SQInteger clear(HSQUIRRELVM vm) { args(vm, 0); auto &value = text(vm); value.value.clear();value.characterColors.clear();value.rubyColors.clear(); value.typing = false; value.typeFrom = 0; return 0; }
SQInteger pushAll(HSQUIRRELVM vm) { args(vm, 0); text(vm).typing = false; return 0; }
// What is drawn: the text without the <I>...</I> tags the engine reads itself (the scripts handle every other tag), the
// slanted ranges in UTF-16 units, and where the part being typed starts.
struct Plain { struct Ruby {long start,length;std::string reading;}; std::string text; std::vector<std::pair<long, long>> italics;std::vector<Ruby> rubies; size_t from = 0; };
Plain plainText(const Text &value) {
    Plain plain; auto &raw = value.value; long units = 0, open = -1; bool placed = false;
    for (size_t i = 0; i < raw.size();) {
        if (!placed && i >= value.typeFrom) { plain.from = plain.text.size(); placed = true; }
        if(raw[i]=='#'){
            auto open=raw.find('{',i+1),close=open==std::string::npos?open:raw.find('}',open+1);
            if(open!=std::string::npos&&close!=std::string::npos&&close+1<raw.size()&&raw[close+1]=='#'){
                auto base=raw.substr(i+1,open-i-1),reading=raw.substr(open+1,close-open-1);long length=0;for(unsigned char c:base)if((c&0xc0)!=0x80)length+=c>=0xf0?2:1;
                if(!base.empty()&&!reading.empty()){plain.rubies.push_back({units,length,reading});plain.text+=base;units+=length;i=close+2;continue;}
            }
        }
        if (raw[i] == '<') {
            bool opening = raw.compare(i, 3, "<I>") == 0 || raw.compare(i, 3, "<i>") == 0, closing = raw.compare(i, 4, "</I>") == 0 || raw.compare(i, 4, "</i>") == 0;
            if (opening) { if (open < 0) open = units; i += 3; continue; }
            if (closing) { if (open >= 0) { plain.italics.push_back({open, units}); open = -1; } i += 4; continue; }
        }
        auto byte = (unsigned char)raw[i];
        if ((byte & 0xC0) != 0x80) units += byte >= 0xF0 ? 2 : 1;
        plain.text += raw[i++];
    }
    if (!placed) plain.from = plain.text.size();
    if (open >= 0) plain.italics.push_back({open, units});
    return plain;
}
// UTF-16 units, the unit Core Text ranges count in.
size_t unitCount(const std::string &bytes, size_t from) {
    size_t units = 0;
    for (size_t i = from; i < bytes.size(); ++i) { auto byte = (unsigned char)bytes[i]; if ((byte & 0xC0) != 0x80) units += byte >= 0xF0 ? 2 : 1; }
    return units;
}
SQInteger resetPath(HSQUIRRELVM vm) { args(vm, 0); auto &value = text(vm); value.path.clear(); value.pathDuration = 0; value.pathElapsed = 0; return 0; }
void samplePath(Text &value) {
    if (value.path.empty() || value.pathDuration <= 0) return;
    double t = tempoProgress(value.pathTempo, std::min(1.0, value.pathElapsed / value.pathDuration));
    double position = t * (value.path.size() - 1);
    size_t i = std::min(value.path.size() - 1, (size_t)position);
    if (i + 1 >= value.path.size()) { value.x = value.path.back().first; value.y = value.path.back().second; return; }
    double f = position - i;
    value.x = value.path[i].first + (value.path[i + 1].first - value.path[i].first) * f;
    value.y = value.path[i].second + (value.path[i + 1].second - value.path[i].second) * f;
}
// Bezier and spline moves share one path follower through the given points, like the sprite one.
SQInteger pathPoint(HSQUIRRELVM vm) {
    if (sq_gettop(vm) < 3 || sq_gettop(vm) > 6) throw std::runtime_error("Text path point expects x, y and optional extras");
    auto x = number(vm, 2), y = number(vm, 3);
    for (SQInteger i = 4; i <= sq_gettop(vm); ++i) number(vm, i);
    auto &value = text(vm);
    if (value.path.size() >= 1024) throw std::runtime_error("Text path point limit reached");
    value.path.push_back({x, y}); return 0;
}
SQInteger beginPath(HSQUIRRELVM vm) {
    args(vm, 2); auto duration = number(vm, 2);
    if (duration < 0 || duration > 86400000) throw std::runtime_error("Invalid text path duration");
    int tempo = 0;
    if (sq_gettype(vm, 3) != OT_NULL) { tempo = integer(vm, 3); if (tempo < 0 || tempo > 60) throw std::runtime_error("Invalid text path tempo"); }
    auto &value = text(vm); value.pathDuration = duration; value.pathElapsed = 0; value.pathTempo = tempo;
    if (duration == 0 && !value.path.empty()) { value.x = value.path.back().first; value.y = value.path.back().second; }
    samplePath(value); return 0;
}
SQInteger effectMethod(HSQUIRRELVM vm){const char *method=nullptr;sq_getstring(vm,-1,&method);std::string name=method?method:"";sq_pop(vm,1);return tn_effect_method(vm,text(vm).effects,name.c_str());}
SQInteger setSurface(HSQUIRRELVM vm){args(vm,1);auto name=string(vm,2);if(strlen(name)>4096)throw std::runtime_error("Invalid text surface");text(vm).surface=std::string(name)=="null"?"":name;return 0;}
SQInteger setFiltering(HSQUIRRELVM vm){args(vm,1);int on=integer(vm,2);if(on!=0&&on!=1)throw std::runtime_error("Invalid text filtering flag");text(vm).filtering=on!=0;return 0;}
SQInteger rubyOffset(HSQUIRRELVM vm){args(vm,1);auto n=integer(vm,2);if(std::abs(double(n))>4096)throw std::runtime_error("Ruby offset too large");text(vm).rubyOffset=n;return 0;}
SQInteger rubyMargin(HSQUIRRELVM vm){args(vm,1);auto n=number(vm,2);if(n<0||n>16)throw std::runtime_error("Invalid ruby margin");text(vm).rubyMargin=n;return 0;}
template<bool ruby> SQInteger characterColor(HSQUIRRELVM vm){
    args(vm,7);int start=integer(vm,2),count=integer(vm,3);std::array<double,3> color{{number(vm,4),number(vm,5),number(vm,6)}};if(start<0||count< -1||start>1000000||count>5)throw std::runtime_error("Invalid character colour range");for(auto c:color)if(c<0||c>1)throw std::runtime_error("Invalid character colour");immediate(vm,7);
    auto &v=text(vm);auto &list=ruby?v.rubyColors:v.characterColors;
    for(auto &style:list)if(style.start==start&&style.slot==count){style.color.set(color,number(vm,7),sq_gettype(vm,8)==OT_NULL?0:integer(vm,8));return 0;}
    if(list.size()>=4096)throw std::runtime_error("Character colour limit reached");Text::CharacterColor style;style.start=start;style.slot=count;style.color.value=v.colors[count<0?0:count];style.color.set(color,number(vm,7),sq_gettype(vm,8)==OT_NULL?0:integer(vm,8));list.push_back(style);return 0;
}
SQInteger transition(HSQUIRRELVM vm){args(vm,6);auto start=number(vm,2),end=number(vm,3),soft=number(vm,4);auto file=std::string(string(vm,5));immediate(vm,6);auto unit=[](double x){return std::max(0.0,std::min(1.0,x>1?x/1000:x));};auto &v=text(vm);CGImageRef rule=nullptr;try{rule=tn_resource_image(vm,file);}catch(const std::exception &){if(file.find('/')!=std::string::npos)throw;}
    if(v.wipeImage)CGImageRelease(v.wipeImage);v.wipeImage=rule;v.wipeFile=file;v.wipeSoftness=unit(soft);v.wipe.value={{unit(start),0,0}};v.wipe.set({{unit(end),0,0}},number(vm,6),sq_gettype(vm,7)==OT_NULL?0:integer(vm,7));return 0;
}
void shakeVector(HSQUIRRELVM vm,int index,std::array<double,3> &out){index=index<0?int(sq_gettop(vm))+index+1:index;for(int i=0;i<2;++i){sq_pushstring(vm,i?"y":"x",-1);if(SQ_FAILED(sq_get(vm,index)))throw std::runtime_error("Text shake needs vector x and y");out[i]=number(vm,-1);sq_pop(vm,1);}}
template<bool random> SQInteger shake(HSQUIRRELVM vm){args(vm,7);std::array<double,3> from{{0,0,0}},to{{0,0,0}};shakeVector(vm,2,from);shakeVector(vm,3,to);auto frequency=number(vm,4);int interpolation=integer(vm,5),beat=integer(vm,8);immediate(vm,6);if(frequency<1||interpolation<0||interpolation>60||beat<0||beat>60)throw std::runtime_error("Invalid text shake timing");auto &v=text(vm);v.shakeInterpolation=interpolation;v.shakeBeatTempo=beat;v.shakePeriod=std::max(1.0,frequency);v.shakePower.value=from;v.shakePower.set(to,number(vm,6),integer(vm,7));v.randomShake=random;return 0;}
template<bool shaking> SQInteger effectActive(HSQUIRRELVM vm){args(vm,0);auto &v=text(vm);sq_pushbool(vm,shaking?v.shakePower.active():v.wipe.active());return 1;}
template<bool shaking,bool set> SQInteger effectTimer(HSQUIRRELVM vm){args(vm,set?1:0);auto &t=shaking?text(vm).shakePower:text(vm).wipe;if(set){auto ms=number(vm,2);if(ms<0||ms>86400000)throw std::runtime_error("Invalid text effect timer");t.seek(ms);return 0;}sq_pushinteger(vm,t.elapsed);return 1;}
SQInteger motionBlur(HSQUIRRELVM vm){args(vm,5);int on=integer(vm,2),count=integer(vm,3),back=integer(vm,6);auto alpha=number(vm,4),latency=number(vm,5);if((on!=0&&on!=1)||count<0||count>64||alpha<0||alpha>1||latency<0||latency>86400000||(back!=0&&back!=1))throw std::runtime_error("Invalid text motion blur");auto &v=text(vm);v.trailMax=on?count:0;v.trailAlpha=alpha;v.trailLatency=latency;v.trailBehind=back!=0;for(auto &t:v.trails)CGImageRelease(t.image);v.trails.clear();return 0;}
SQInteger transitionFile(HSQUIRRELVM vm){args(vm,0);auto &v=text(vm);sq_pushstring(vm,v.wipeFile.c_str(),SQInteger(v.wipeFile.size()));return 1;}
SQInteger setMask(HSQUIRRELVM vm) { args(vm, 1); std::string name = string(vm, 2); text(vm).mask = name == "null" ? std::string() : name; return 0; }
SQInteger linkText(HSQUIRRELVM vm) { args(vm, 1); text(vm).link = string(vm, 2); return 0; }
// Typing times are in seconds. ponytail: the speed arrives as the config slider's value over 1000 (0 = at once, default
// 0.55); a tenth of a second per character at full scale is a guess at the original's pace. The scripts cap a line at
// maxTypingTime (1.2 s).
SQInteger beginType(HSQUIRRELVM vm) {
    args(vm, 1); auto kind = sq_gettype(vm, 2);
    if (kind != OT_BOOL && kind != OT_NULL) integer(vm, 2);
    auto &value = text(vm);
    if (value.typeFrom > value.value.size()) value.typeFrom = 0;
    auto plain = plainText(value);
    double total = unitCount(plain.text, plain.from) * value.typingSpeed / 10;
    if (value.maxTypingTime > 0) total = std::min(total, value.maxTypingTime);
    if (total > 0) total = std::max(total, value.minTypingTime);
    value.typeTotal = total; value.typingTimer = 0; value.typing = total > 0;
    return 0;
}
SQInteger isTyping(HSQUIRRELVM vm) { args(vm, 0); sq_pushbool(vm, text(vm).typing ? SQTrue : SQFalse); return 1; }
double typingValue(HSQUIRRELVM vm) {
    auto value = number(vm, 2);
    if (value < 0 || value > 86400) throw std::runtime_error("Invalid typing value");
    return value;
}
SQInteger setTypingSpeed(HSQUIRRELVM vm) { args(vm, 1); text(vm).typingSpeed = typingValue(vm); return 0; }
SQInteger getTypingSpeed(HSQUIRRELVM vm) { args(vm, 0); sq_pushfloat(vm, text(vm).typingSpeed); return 1; }
SQInteger setMinTypingTime(HSQUIRRELVM vm) { args(vm, 1); text(vm).minTypingTime = typingValue(vm); return 0; }
SQInteger getMinTypingTime(HSQUIRRELVM vm) { args(vm, 0); sq_pushfloat(vm, text(vm).minTypingTime); return 1; }
SQInteger setMaxTypingTime(HSQUIRRELVM vm) { args(vm, 1); text(vm).maxTypingTime = typingValue(vm); return 0; }
SQInteger getMaxTypingTime(HSQUIRRELVM vm) { args(vm, 0); sq_pushfloat(vm, text(vm).maxTypingTime); return 1; }
SQInteger setTypingThreshold(HSQUIRRELVM vm) { args(vm, 1); text(vm).typingThreshold = typingValue(vm); return 0; }
SQInteger setTypingTimer(HSQUIRRELVM vm) { args(vm, 1); auto &value = text(vm); value.typingTimer = typingValue(vm); if (value.typingTimer >= value.typeTotal) value.typing = false; return 0; }
SQInteger getTypingTimer(HSQUIRRELVM vm) { args(vm, 0); sq_pushfloat(vm, text(vm).typingTimer); return 1; }
SQInteger setField(HSQUIRRELVM vm) {
    args(vm, 3); auto width = integer(vm, 2), height = integer(vm, 3); integer(vm, 4);
    if (width < 0 || height < 0 || width > 16384 || height > 16384) throw std::runtime_error("Invalid text field");
    text(vm).width = width; text(vm).height = height; return 0;
}
SQInteger getFieldSize(HSQUIRRELVM vm) { args(vm, 0); auto &value = text(vm); results(vm, {value.width, value.height}); return 0; }
SQInteger setPitchSpace(HSQUIRRELVM vm) { args(vm, 2); auto &value = text(vm); value.pitchSpace = integer(vm, 2); integer(vm, 3); return 0; }
SQInteger setRowSpace(HSQUIRRELVM vm) { args(vm, 1); text(vm).rowSpace = integer(vm, 2); return 0; }
SQInteger oneInteger(HSQUIRRELVM vm) { args(vm, 1); text(vm); integer(vm, 2); return 0; }
SQInteger priority(HSQUIRRELVM vm) { args(vm, 1); text(vm).priority = integer(vm, 2); return 0; }
SQInteger getPriority(HSQUIRRELVM vm) { args(vm, 0); sq_pushinteger(vm, text(vm).priority); return 1; }
SQInteger erase(HSQUIRRELVM vm) { args(vm, 1); auto value = integer(vm, 2); if (value != 0 && value != 1) throw std::runtime_error("Invalid text erase flag"); text(vm).erased = value; return 0; }
SQInteger getErase(HSQUIRRELVM vm) { args(vm, 0); sq_pushinteger(vm, text(vm).erased); return 1; }
SQInteger fade(HSQUIRRELVM vm) {
    args(vm, 3); auto target = number(vm, 2); auto duration = integer(vm, 3), tempo = integer(vm, 4);
    if (target < 0 || target > 1 || duration < 0 || duration > 86400000 || tempo < 0 || tempo > 60) throw std::runtime_error("Invalid fade or unsupported tempo");
    auto &value = text(vm); value.fadeFrom = value.alpha; value.fadeTarget = target; value.fadeDuration = duration; value.fadeElapsed = 0; value.fadeTempo = tempo;
    if (duration == 0) value.alpha = target; return 0;
}
SQInteger getFade(HSQUIRRELVM vm) { args(vm, 0); sq_pushfloat(vm, text(vm).alpha); return 1; }
SQInteger isFading(HSQUIRRELVM vm) { args(vm, 0); auto &value = text(vm); sq_pushbool(vm, value.fadeElapsed < value.fadeDuration); return 1; }
SQInteger getFadeTimer(HSQUIRRELVM vm) { args(vm, 0); sq_pushinteger(vm, text(vm).fadeElapsed); return 1; }
SQInteger setFadeTimer(HSQUIRRELVM vm) {
    args(vm, 1); auto elapsed = number(vm, 2); auto &value = text(vm);
    if (!std::isfinite(elapsed) || elapsed < 0) throw std::runtime_error("Invalid text fade timer");
    value.fadeElapsed = std::min<double>(elapsed, value.fadeDuration);
    value.alpha = value.fadeFrom + (value.fadeTarget - value.fadeFrom) * (value.fadeDuration > 0 ? tempoProgress(value.fadeTempo, value.fadeElapsed / value.fadeDuration) : 1);
    return 0;
}
SQInteger move(HSQUIRRELVM vm) {
    args(vm, 4); auto x = number(vm, 2), y = number(vm, 3); auto duration = number(vm, 4); auto curve = tempo(vm, 5);
    if (duration < 0 || duration > 86400000) throw std::runtime_error("Invalid text move");
    auto &value = text(vm);
    value.moveFromX = value.x; value.moveFromY = value.y; value.moveTargetX = x; value.moveTargetY = y;
    value.moveDuration = duration; value.moveElapsed = 0; value.moveTempo = curve;
    if (duration == 0) { value.x = x; value.y = y; } return 0;
}
SQInteger getMove(HSQUIRRELVM vm) { args(vm, 0); auto &value = text(vm); results(vm, {value.x, value.y, 0}); return 0; }
SQInteger isMoving(HSQUIRRELVM vm) { args(vm, 0); auto &value = text(vm); sq_pushbool(vm, value.moveElapsed < value.moveDuration); return 1; }
SQInteger scale(HSQUIRRELVM vm) {
    args(vm, 4); auto x = number(vm, 2), y = number(vm, 3); auto duration = number(vm, 4); auto curve = tempo(vm, 5);
    if (duration < 0 || duration > 86400000) throw std::runtime_error("Invalid text scale");
    auto &value = text(vm);
    value.scaleFromX = value.scaleX; value.scaleFromY = value.scaleY; value.scaleTargetX = x; value.scaleTargetY = y;
    value.scaleDuration = duration; value.scaleElapsed = 0; value.scaleTempo = curve;
    if (duration == 0) { value.scaleX = x; value.scaleY = y; } return 0;
}
SQInteger getScale(HSQUIRRELVM vm) { args(vm, 0); auto &value = text(vm); results(vm, {value.scaleX, value.scaleY}); return 0; }
SQInteger isScaling(HSQUIRRELVM vm) { args(vm, 0); auto &value = text(vm); sq_pushbool(vm, value.scaleElapsed < value.scaleDuration); return 1; }
SQInteger rotate(HSQUIRRELVM vm) {
    args(vm, 5); auto x = number(vm, 2), y = number(vm, 3), z = number(vm, 4); auto duration = number(vm, 5); auto curve = tempo(vm, 6);
    if (duration < 0 || duration > 86400000) throw std::runtime_error("Invalid text rotate");
    auto &value = text(vm);
    value.rotFrom[0] = value.rotX; value.rotFrom[1] = value.rotY; value.rotFrom[2] = value.rotZ;
    value.rotTarget[0] = x; value.rotTarget[1] = y; value.rotTarget[2] = z;
    value.rotDuration = duration; value.rotElapsed = 0; value.rotTempo = curve;
    if (duration == 0) { value.rotX = x; value.rotY = y; value.rotZ = z; } return 0;
}
SQInteger getRotate(HSQUIRRELVM vm) { args(vm, 0); auto &value = text(vm); results(vm, {value.rotX, value.rotY, value.rotZ}); return 0; }
SQInteger isRotating(HSQUIRRELVM vm) { args(vm, 0); auto &value = text(vm); sq_pushbool(vm, value.rotElapsed < value.rotDuration); return 1; }
SQInteger getSize(HSQUIRRELVM vm) {
    args(vm, 0); auto &value = text(vm);
    // ponytail: field size when there is nothing measurable; otherwise CoreText extent so choice hitboxes match content.
    if (!value.value.empty() && value.face) {
        auto bytes = CFStringCreateWithBytes(nullptr, reinterpret_cast<const UInt8 *>(plainText(value).text.data()), plainText(value).text.size(), kCFStringEncodingUTF8, false);
        if (bytes) {
            const void *keys[] = {kCTFontAttributeName}; const void *values[] = {value.face};
            auto attributes = CFDictionaryCreate(nullptr, keys, values, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
            auto attributed = CFAttributedStringCreate(nullptr, bytes, attributes);
            auto framesetter = CTFramesetterCreateWithAttributedString(attributed);
            if (framesetter) {
                double constraintW = value.width > 0 ? value.width : 1000000;
                double constraintH = value.height > 0 ? value.height : 1000000;
                auto size = CTFramesetterSuggestFrameSizeWithConstraints(framesetter, CFRangeMake(0, 0), nullptr, CGSizeMake(constraintW, constraintH), nullptr);
                CFRelease(framesetter);
                CFRelease(attributed); CFRelease(attributes); CFRelease(bytes);
                if (std::isfinite(size.width) && std::isfinite(size.height))
                    { results(vm, {std::max(0.0, (double)size.width), std::max(0.0, (double)size.height)}); return 0; }
                results(vm, {value.width, value.height}); return 0;
            }
            CFRelease(attributed); CFRelease(attributes); CFRelease(bytes);
        }
    }
    results(vm, {value.width, value.height}); return 0;
}
SQInteger setCenter(HSQUIRRELVM vm) { args(vm, 2); text(vm).centerX = number(vm, 2); text(vm).centerY = number(vm, 3); return 0; }
SQInteger setPivot(HSQUIRRELVM vm) { args(vm, 2); text(vm).pivotX = number(vm, 2); text(vm).pivotY = number(vm, 3); return 0; }
SQInteger setOriginCoord(HSQUIRRELVM vm) { args(vm, 2); text(vm).originX = integer(vm, 2); text(vm).originY = integer(vm, 3); return 0; }
SQInteger setBlendMode(HSQUIRRELVM vm) { args(vm, 1); auto mode = integer(vm, 2); if (mode < 0 || mode > 5) throw std::runtime_error("Unsupported text blend mode"); text(vm).blend = mode; return 0; }
SQInteger timeScale(HSQUIRRELVM vm) { args(vm, 1); auto value = number(vm, 2); if (value < 0) throw std::runtime_error("Negative text timescale"); text(vm).timeScale = value; return 0; }
SQInteger getString(HSQUIRRELVM vm) { args(vm, 0); auto &value = text(vm).value; sq_pushstring(vm, value.c_str(), value.size()); return 1; }
SQInteger getFontColor(HSQUIRRELVM vm) {
    args(vm, 1); auto index = integer(vm, 2);
    if (index < 0 || index >= 6) throw std::runtime_error("Invalid text color index");
    auto &value = text(vm);
    results(vm, {value.colors[index][0], value.colors[index][1], value.colors[index][2], value.alpha});
    return 0;
}
SQInteger getCharacterRect(HSQUIRRELVM vm) {
    args(vm, 1); auto index = integer(vm, 2);
    auto &value = text(vm);
    if (!value.face) throw std::runtime_error("Text font is not set");
    auto bytes = CFStringCreateWithBytes(nullptr, reinterpret_cast<const UInt8 *>(plainText(value).text.data()), plainText(value).text.size(), kCFStringEncodingUTF8, false);
    if (!bytes) throw std::runtime_error("Text is not valid UTF-8");
    // Code-point index, as CountTextLength reports, mapped to UTF-16 for Core Text.
    CFIndex points = 0, target = -1, targetUnits = 0, units = 0;
    auto plain=plainText(value).text;
    const unsigned char *p = reinterpret_cast<const unsigned char *>(plain.data());
    const unsigned char *end = p + plain.size();
    while (p < end) {
        unsigned char c = *p;
        CFIndex step; size_t length;
        if (c < 0x80) { step = 1; length = 1; }
        else if ((c & 0xE0) == 0xC0) { step = 1; length = 2; }
        else if ((c & 0xF0) == 0xE0) { step = 1; length = 3; }
        else if ((c & 0xF8) == 0xF0) { step = 2; length = 4; }
        else { step = 1; length = 1; }
        if (length > (size_t)(end - p)) length = end - p;
        if (points == index) { target = units; targetUnits = step; }
        units += step; p += length; ++points;
    }
    double x = 0, y = 0, w = 0, h = 0;
    int width = tn_screen_width(vm), height = tn_screen_height(vm);
    auto fieldWidth = value.width > 0 ? value.width : width - value.x;
    auto fieldHeight = value.height > 0 ? value.height : height - value.y;
    if (target >= 0 && fieldWidth > 0 && fieldHeight > 0) {
        const void *keys[] = {kCTFontAttributeName}; const void *values[] = {value.face};
        auto attributes = CFDictionaryCreate(nullptr, keys, values, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
        auto attributed = CFAttributedStringCreate(nullptr, bytes, attributes);
        auto framesetter = CTFramesetterCreateWithAttributedString(attributed);
        auto path = CGPathCreateWithRect(CGRectMake(value.x, height - value.y - fieldHeight, fieldWidth, fieldHeight), nullptr);
        auto frame = CTFramesetterCreateFrame(framesetter, CFRangeMake(0, 0), path, nullptr);
        if (frame) {
            CFArrayRef lines = CTFrameGetLines(frame);
            CFIndex count = lines ? CFArrayGetCount(lines) : 0;
            std::vector<CGPoint> origins(count);
            if (count) CTFrameGetLineOrigins(frame, CFRangeMake(0, count), origins.data());
            // ponytail: an index past every laid-out line (trailing break) reports the last line end.
            for (CFIndex i = 0; i < count; ++i) {
                auto line = (CTLineRef)CFArrayGetValueAtIndex(lines, i);
                auto range = CTLineGetStringRange(line);
                bool last = i + 1 == count;
                if ((target >= range.location && target < range.location + range.length) ||
                    (last && target >= range.location + range.length)) {
                    CGFloat ascent, descent, leading;
                    CTLineGetTypographicBounds(line, &ascent, &descent, &leading);
                    // ponytail: line origins come back relative to the field path, so the field offset is added here.
                    CFIndex edge = last ? std::min(target, range.location + range.length) : target;
                    double x0 = value.x + origins[i].x + CTLineGetOffsetForStringIndex(line, edge, nullptr);
                    CFIndex next = last && edge == range.location + range.length ? edge
                        : std::min(edge + targetUnits, range.location + range.length);
                    double x1 = value.x + origins[i].x + CTLineGetOffsetForStringIndex(line, next, nullptr);
                    x = x0; w = std::max(0.0, x1 - x0); h = ascent + descent;
                    y = value.y + (fieldHeight - origins[i].y - ascent);
                    break;
                }
            }
            CFRelease(frame);
        }
        CGPathRelease(path); CFRelease(framesetter); CFRelease(attributed); CFRelease(attributes);
    }
    CFRelease(bytes);
    results(vm, {x, y, w, h}); return 0;
}
template<SQFUNCTION function> SQInteger checked(HSQUIRRELVM vm) { try { return function(vm); } catch (const std::exception &error) { return sq_throwerror(vm, error.what()); } }
}

void tn_add_state_fallbacks(HSQUIRRELVM vm);
void tn_register_text(HSQUIRRELVM vm) {
    sq_pushroottable(vm); sq_pushstring(vm, "SQText", -1); sq_newclass(vm, SQFalse); sq_settypetag(vm, -1, &textTag);
    struct Method { const char *name; SQFUNCTION function; };
    const Method methods[] = {
        {"constructor", checked<construct>}, {"initialize", checked<initialize>}, {"setFont", checked<setFont>}, {"setRubyFont", checked<setRubyFont>},
        {"setShadow", checked<setShadow>}, {"setShadowShadingParameter", checked<setShadowShading>}, {"setFontColor", checked<setColor>},
        {"setShadowColor", checked<setShadowColor>}, {"getFontColor", checked<getFontColor>}, {"getCharacterRect", checked<getCharacterRect>}, {"create", checked<create>}, {"print", checked<print>}, {"clear", checked<clear>}, {"pushAll", checked<pushAll>},
        {"beginType", checked<beginType>}, {"resetType", checked<pushAll>}, {"resetSpline", checked<resetPath>}, {"resetBezier", checked<resetPath>},
        {"setBezier", checked<pathPoint>}, {"setSpline", checked<pathPoint>}, {"beginBezier", checked<beginPath>}, {"beginSpline", checked<beginPath>},
        {"getTransitionFilename",checked<transitionFile>},{"transition", checked<transition>}, {"shake", checked<shake<false>>}, {"randomShake", checked<shake<true>>}, {"setBlur", checked<motionBlur>},
        {"setCharacterColor", checked<characterColor<false>>}, {"setMask", checked<setMask>}, {"setSurface", checked<setSurface>},
        {"setTextureFiltering", checked<setFiltering>}, {"link", checked<linkText>},
        {"isTyping", checked<isTyping>}, {"setField", checked<setField>},
        {"setTypingSpeed", checked<setTypingSpeed>}, {"getTypingSpeed", checked<getTypingSpeed>},
        {"setMinTypingTime", checked<setMinTypingTime>}, {"getMinTypingTime", checked<getMinTypingTime>},
        {"setMaxTypingTime", checked<setMaxTypingTime>}, {"getMaxTypingTime", checked<getMaxTypingTime>},
        {"setTypingThreshold", checked<setTypingThreshold>}, {"setTypingTimer", checked<setTypingTimer>}, {"getTypingTimer", checked<getTypingTimer>},
        {"getFieldSize", checked<getFieldSize>}, {"setPitchSpace", checked<setPitchSpace>}, {"setRowSpace", checked<setRowSpace>},
        {"setRubyOffset", checked<rubyOffset>},{"setRubyMarginRate",checked<rubyMargin>},{"setRubyColor",checked<characterColor<true>>}, {"setPriority", checked<priority>}, {"getPriority", checked<getPriority>}, {"setErase", checked<erase>},
        {"getErase", checked<getErase>}, {"move", checked<move>}, {"getMove", checked<getMove>}, {"scale", checked<scale>}, {"getScale", checked<getScale>},
        {"rotate", checked<rotate>}, {"getRotate", checked<getRotate>}, {"getSize", checked<getSize>},
        {"isMoving", checked<isMoving>}, {"isScaling", checked<isScaling>}, {"isRotating", checked<isRotating>}, {"isTransitioning",checked<effectActive<false>>},{"isShaking",checked<effectActive<true>>},{"getTransitionTimer",checked<effectTimer<false,false>>},{"setTransitionTimer",checked<effectTimer<false,true>>},{"getShakeTimer",checked<effectTimer<true,false>>},{"setShakeTimer",checked<effectTimer<true,true>>},
        {"setCenter", checked<setCenter>}, {"setPivot", checked<setPivot>}, {"setOriginCoord", checked<setOriginCoord>}, {"setBlendMode", checked<setBlendMode>},
        {"setTimeScale", checked<timeScale>}, {"getString", checked<getString>},
        {"fade", checked<fade>}, {"getFade", checked<getFade>}, {"isFading", checked<isFading>}, {"getFadeTimer", checked<getFadeTimer>}, {"setFadeTimer", checked<setFadeTimer>}
    };
    for (auto method : methods) { sq_pushstring(vm, method.name, -1); sq_newclosure(vm, method.function, 0); sq_setnativeclosurename(vm, -1, method.name); sq_newslot(vm, -3, SQFalse); }
    tn_register_effect_methods(vm,checked<effectMethod>);
    tn_add_state_fallbacks(vm);
    sq_newslot(vm, -3, SQFalse); sq_pop(vm, 1);
}

void tn_advance_texts(HSQUIRRELVM vm, double seconds) {
    for (auto pointer : tn_texts(vm)) {
        auto &value = *static_cast<Text *>(pointer);
        double ms=seconds*1000*value.timeScale;value.effects.advance(ms);value.wipe.advance(ms);value.shakePower.advance(ms);value.trailClock+=ms;
        for(int i=0;i<6;++i){value.colorTracks[i].advance(ms);value.colors[i]=value.colorTracks[i].value;value.shadowTracks[i].advance(ms);value.shadowColors[i]=value.shadowTracks[i].value;}
        for(auto &c:value.characterColors)c.color.advance(ms);for(auto &c:value.rubyColors)c.color.advance(ms);
        if (value.typing) {
            value.typingTimer += seconds * value.timeScale;
            if (value.typingTimer >= value.typeTotal) { value.typingTimer = value.typeTotal; value.typing = false; }
        }
        if (value.fadeElapsed < value.fadeDuration) {
            value.fadeElapsed = std::min(value.fadeDuration, value.fadeElapsed + seconds * 1000 * value.timeScale);
            value.alpha = value.fadeFrom + (value.fadeTarget - value.fadeFrom) * tempoProgress(value.fadeTempo, value.fadeElapsed / value.fadeDuration);
        }
        if (value.pathElapsed < value.pathDuration) {
            value.pathElapsed = std::min(value.pathDuration, value.pathElapsed + seconds * 1000 * value.timeScale);
            samplePath(value);
        }
        if (value.moveElapsed < value.moveDuration) {
            value.moveElapsed = std::min(value.moveDuration, value.moveElapsed + seconds * 1000 * value.timeScale);
            auto progress = tempoProgress(value.moveTempo, value.moveElapsed / value.moveDuration);
            value.x = value.moveFromX + (value.moveTargetX - value.moveFromX) * progress;
            value.y = value.moveFromY + (value.moveTargetY - value.moveFromY) * progress;
        }
        if (value.scaleElapsed < value.scaleDuration) {
            value.scaleElapsed = std::min(value.scaleDuration, value.scaleElapsed + seconds * 1000 * value.timeScale);
            auto progress = tempoProgress(value.scaleTempo, value.scaleElapsed / value.scaleDuration);
            value.scaleX = value.scaleFromX + (value.scaleTargetX - value.scaleFromX) * progress;
            value.scaleY = value.scaleFromY + (value.scaleTargetY - value.scaleFromY) * progress;
        }
        if (value.rotElapsed < value.rotDuration) {
            value.rotElapsed = std::min(value.rotDuration, value.rotElapsed + seconds * 1000 * value.timeScale);
            auto progress = tempoProgress(value.rotTempo, value.rotElapsed / value.rotDuration);
            value.rotX = value.rotFrom[0] + (value.rotTarget[0] - value.rotFrom[0]) * progress;
            value.rotY = value.rotFrom[1] + (value.rotTarget[1] - value.rotFrom[1]) * progress;
            value.rotZ = value.rotFrom[2] + (value.rotTarget[2] - value.rotFrom[2]) * progress;
        }
    }
}

CGImageRef tn_copy_effect_texture(HSQUIRRELVM vm,const char *name);
bool tn_link_transform(HSQUIRRELVM vm,const char *name,CGAffineTransform *transform);
bool tn_surface_exists(HSQUIRRELVM vm,const char *name);
namespace {
CFIndex characterUnit(CFStringRef string,int index){CFIndex at=0,length=CFStringGetLength(string);for(int n=0;n<index&&at<length;++n){auto c=CFStringGetCharacterAtIndex(string,at++);if(CFStringIsSurrogateHighCharacter(c)&&at<length&&CFStringIsSurrogateLowCharacter(CFStringGetCharacterAtIndex(string,at)))++at;}return at;}
CGImageRef textBitmap(HSQUIRRELVM vm,Text &value,int width,int height) {
    TNVisualState key;double typing=value.typing?value.typingTimer:0;uintptr_t face=uintptr_t(value.face),rubyFace=uintptr_t(value.rubyFace);
    double fieldWidth=value.width>0?value.width:std::max(1.0,width-value.x),fieldHeight=value.height>0?value.height:std::max(1.0,height-value.y);
    key.fields(value.value,face,rubyFace,fieldWidth,fieldHeight,value.width,value.height,width,height,value.pitchSpace,value.rowSpace,value.colors,value.shadowColors,value.antialias,value.rubyOffset,value.rubyMargin,value.rubyAlpha,value.shadowX,value.shadowAlpha,value.shadowBlur,value.shadowExponent,value.shadowType,value.effects,value.typing,typing,value.typeFrom,value.typeTotal);
    for(auto list:{&value.characterColors,&value.rubyColors}){uint32_t n=uint32_t(list->size());key.field(n);for(auto &style:*list)key.fields(style.start,style.slot,style.color.value);}
    bool cache=value.effects.displacement.empty()&&value.effects.ditherFile.empty();if(cache&&value.raster&&value.rasterKey==key.bytes)return CGImageRetain(value.raster);
    auto plain=plainText(value);auto string=CFStringCreateWithBytes(nullptr,reinterpret_cast<const UInt8 *>(plain.text.data()),plain.text.size(),kCFStringEncodingUTF8,false);
    if(!string)throw std::runtime_error("Text is not valid UTF-8");
    size_t w=size_t(std::ceil(fieldWidth)),h=size_t(std::ceil(fieldHeight));if(w>16384||h>16384||w*h>64*1024*1024){CFRelease(string);throw std::runtime_error("Text render size limit exceeded");}
    auto space=CGColorSpaceCreateWithName(kCGColorSpaceSRGB);auto context=CGBitmapContextCreate(nullptr,w,h,8,0,space,kCGImageAlphaPremultipliedLast);CGColorSpaceRelease(space);if(!context){CFRelease(string);throw std::runtime_error("Cannot allocate text layer");}
    auto color=CGColorCreateGenericRGB(value.colors[0][0],value.colors[0][1],value.colors[0][2],1);
    const void *keys[]={kCTFontAttributeName,kCTForegroundColorAttributeName};const void *values[]={value.face,color};
    auto attributes=CFDictionaryCreate(nullptr,keys,values,2,&kCFTypeDictionaryKeyCallBacks,&kCFTypeDictionaryValueCallBacks);
    auto full=CFStringGetLength(string);auto attributed=CFAttributedStringCreateMutable(nullptr,0);CFAttributedStringReplaceString(attributed,CFRangeMake(0,0),string);CFAttributedStringSetAttributes(attributed,CFRangeMake(0,full),attributes,true);
    if(value.pitchSpace!=0){double kern=value.pitchSpace;auto n=CFNumberCreate(nullptr,kCFNumberDoubleType,&kern);CFAttributedStringSetAttribute(attributed,CFRangeMake(0,full),kCTKernAttributeName,n);CFRelease(n);}
    if(value.rowSpace!=0){CGFloat space=value.rowSpace;CTParagraphStyleSetting setting={kCTParagraphStyleSpecifierLineSpacingAdjustment,sizeof(space),&space};auto style=CTParagraphStyleCreate(&setting,1);CFAttributedStringSetAttribute(attributed,CFRangeMake(0,full),kCTParagraphStyleAttributeName,style);CFRelease(style);}
    if(!plain.italics.empty()){auto slant=CGAffineTransformMake(1,0,.2,1,0,0);auto italic=CTFontCreateCopyWithAttributes(value.face,0,&slant,nullptr);for(auto &range:plain.italics)if(range.second>range.first&&range.second<=full)CFAttributedStringSetAttribute(attributed,CFRangeMake(range.first,range.second-range.first),kCTFontAttributeName,italic);CFRelease(italic);}
    for(auto &style:value.characterColors){CFIndex start=characterUnit(string,style.start),end=characterUnit(string,style.start+1);if(end>start){auto c=style.color.value;auto ink=CGColorCreateGenericRGB(c[0],c[1],c[2],1);CFAttributedStringSetAttribute(attributed,CFRangeMake(start,end-start),kCTForegroundColorAttributeName,ink);CGColorRelease(ink);}}
    CFIndex shown=full;
    if(value.typing&&value.typeTotal>0){auto typed=CFIndex(unitCount(plain.text,plain.from));shown=full-typed+CFIndex(typed*std::min(1.0,value.typingTimer/value.typeTotal));if(shown>0&&shown<full)shown=CFStringGetRangeOfComposedCharactersAtIndex(string,shown).location;}
    for(size_t i=0;i<plain.rubies.size();++i){auto &ruby=plain.rubies[i];auto reading=CFStringCreateWithBytes(nullptr,reinterpret_cast<const UInt8 *>(ruby.reading.data()),ruby.reading.size(),kCFStringEncodingUTF8,false);if(!reading)continue;
        auto attrs=CFDictionaryCreateMutableCopy(nullptr,0,attributes);auto face=value.rubyFace;if(!face)face=CTFontCreateCopyWithAttributes(value.face,CTFontGetSize(value.face)*.5,nullptr,nullptr);else CFRetain(face);
        CFDictionarySetValue(attrs,kCTFontAttributeName,face);auto ink=value.colors[0];for(auto &style:value.rubyColors)if(style.start==int(i))ink=style.color.value;
        double alpha=ruby.start<shown?value.rubyAlpha:0;auto c=CGColorCreateGenericRGB(ink[0],ink[1],ink[2],alpha);CFDictionarySetValue(attrs,kCTForegroundColorAttributeName,c);
        double offset=value.rubyOffset;auto baseline=CFNumberCreate(nullptr,kCFNumberDoubleType,&offset);CFDictionarySetValue(attrs,kCTBaselineOffsetAttributeName,baseline);
        auto annotation=CTRubyAnnotationCreateWithAttributes(value.rubyMargin<1?kCTRubyAlignmentDistributeSpace:kCTRubyAlignmentCenter,kCTRubyOverhangNone,kCTRubyPositionBefore,reading,attrs);if(annotation){CFAttributedStringSetAttribute(attributed,CFRangeMake(ruby.start,ruby.length),kCTRubyAnnotationAttributeName,annotation);CFRelease(annotation);}
        CFRelease(baseline);CGColorRelease(c);CFRelease(face);CFRelease(attrs);CFRelease(reading);
    }
    if(shown<full){auto clear=CGColorCreateGenericRGB(0,0,0,0);CFAttributedStringSetAttribute(attributed,CFRangeMake(shown,full-shown),kCTForegroundColorAttributeName,clear);CGColorRelease(clear);}
    auto framesetter=CTFramesetterCreateWithAttributedString(attributed);
    auto path=CGPathCreateWithRect(CGRectMake(0,0,fieldWidth,fieldHeight),nullptr);
    auto frame=CTFramesetterCreateFrame(framesetter,CFRangeMake(0,0),path,nullptr);CGContextSetTextMatrix(context,CGAffineTransformIdentity);CGContextSetShouldAntialias(context,value.antialias);

    CTFrameDraw(frame,context);
    auto image=CGBitmapContextCreateImage(context);CGContextRelease(context);CFRelease(frame);CGPathRelease(path);CFRelease(framesetter);CFRelease(attributed);CFRelease(attributes);CGColorRelease(color);CFRelease(string);
    auto shadowed=tn_shadow_image(image,value.shadowType,value.shadowX,value.shadowAlpha,value.shadowExponent,value.shadowBlur,value.shadowColors[0]);CGImageRelease(image);image=shadowed;
    CGImageRef map=nullptr,dither=nullptr;
    try{if(!value.effects.displacement.empty())map=tn_copy_effect_texture(vm,value.effects.displacement.c_str());if(!value.effects.ditherFile.empty())dither=tn_copy_effect_texture(vm,value.effects.ditherFile.c_str());auto filtered=tn_effect_image(image,value.effects,map,dither);CGImageRelease(image);image=filtered;}catch(...){if(map)CGImageRelease(map);if(dither)CGImageRelease(dither);CGImageRelease(image);throw;}
    if(map)CGImageRelease(map);if(dither)CGImageRelease(dither);if(value.raster)CGImageRelease(value.raster);value.raster=CGImageRetain(image);value.rasterKey=std::move(key.bytes);return image;
}
void drawText(HSQUIRRELVM vm,CGContextRef context,Text &v,int width,int height){
    if(v.erased||v.value.empty()||!v.face||v.wipe.value[0]<=0)return;
    // An invisible text costs a full rasterisation in Core Graphics; skip it unless trails or Copy blending need the pass.
    if(v.alpha<=0&&v.trailMax==0&&v.trails.empty()&&v.blend!=0)return;
    auto image=textBitmap(vm,v,width,height);double w=CGImageGetWidth(image),h=CGImageGetHeight(image),alpha=v.alpha;
    CGContextSaveGState(context);
    if(!v.mask.empty())if(auto mask=tn_mask_coverage(vm,v.mask.c_str(),width,height)){CGContextClipToMask(context,CGRectMake(0,0,width,height),mask);CGImageRelease(mask);}
    double shakeX=0,shakeY=0;if(v.shakePower.active()){auto q=v.shakePower.value;shakeX=tn_shake_axis(v.shakePower.elapsed,v.shakePeriod,q[0],v.randomShake,v.shakeInterpolation,v.shakeBeatTempo,0,17);shakeY=tn_shake_axis(v.shakePower.elapsed,v.shakePeriod,q[1],v.randomShake,v.shakeInterpolation,v.shakeBeatTempo,1,17);}
    CGContextTranslateCTM(context,0,height);CGContextScaleCTM(context,1,-1);
    CGAffineTransform parent=CGAffineTransformIdentity;if(!v.link.empty())tn_link_transform(vm,v.link.c_str(),&parent);CGContextConcatCTM(context,parent);
    double px=v.centerX!=0?v.centerX:w/2+v.pivotX,py=v.centerY!=0?v.centerY:h/2+v.pivotY;
    auto transform=CGAffineTransformMakeTranslation(v.x+shakeX+px,v.y+shakeY+py);transform=CGAffineTransformRotate(transform,v.rotZ*M_PI/180);transform=CGAffineTransformScale(transform,v.scaleX*std::cos(v.rotY*M_PI/180),v.scaleY*std::cos(v.rotX*M_PI/180));transform=CGAffineTransformTranslate(transform,-px,-py);
    auto trails=[&](){for(size_t i=0;i<v.trails.size();++i){auto &trail=v.trails[i];CGContextSaveGState(context);CGContextSetAlpha(context,alpha*v.trailAlpha*(i+1)/v.trails.size());CGContextConcatCTM(context,trail.transform);double tw=CGImageGetWidth(trail.image),th=CGImageGetHeight(trail.image);CGContextTranslateCTM(context,0,th);CGContextScaleCTM(context,1,-1);CGContextDrawImage(context,CGRectMake(0,0,tw,th),trail.image);CGContextRestoreGState(context);}};
    if(v.trailBehind)trails();CGContextSaveGState(context);CGContextConcatCTM(context,transform);
    if(v.wipe.value[0]<1){if(v.wipeImage){auto space=CGColorSpaceCreateDeviceGray();size_t rw=CGImageGetWidth(v.wipeImage),rh=CGImageGetHeight(v.wipeImage);std::vector<uint8_t> pixels(rw*rh);auto c=CGBitmapContextCreate(pixels.data(),rw,rh,8,rw,space,kCGImageAlphaNone);CGContextDrawImage(c,CGRectMake(0,0,rw,rh),v.wipeImage);double soft=std::max(1.0/255,v.wipeSoftness),edge=v.wipe.value[0]*(1+soft);for(auto &p:pixels)p=uint8_t(std::lround(255*std::max(0.0,std::min(1.0,(edge-p/255.0)/soft))));auto mask=CGBitmapContextCreateImage(c);CGContextRelease(c);CGColorSpaceRelease(space);CGContextTranslateCTM(context,0,h);CGContextScaleCTM(context,1,-1);CGContextClipToMask(context,CGRectMake(0,0,w,h),mask);CGImageRelease(mask);CGContextScaleCTM(context,1,-1);CGContextTranslateCTM(context,0,-h);}else alpha*=v.wipe.value[0];}
    CGBlendMode modes[]={kCGBlendModeCopy,kCGBlendModeNormal,kCGBlendModePlusLighter,kCGBlendModeDarken,kCGBlendModeMultiply,kCGBlendModeScreen};CGContextSetBlendMode(context,modes[v.blend]);CGContextSetAlpha(context,std::max(0.0,std::min(1.0,alpha)));CGContextSetInterpolationQuality(context,v.filtering?kCGInterpolationMedium:kCGInterpolationNone);
    CGContextTranslateCTM(context,0,h);CGContextScaleCTM(context,1,-1);CGContextDrawImage(context,CGRectMake(0,0,w,h),image);
    CGContextRestoreGState(context);if(!v.trailBehind)trails();
    if(v.trailMax>0&&(v.trails.empty()||(v.trailClock>0&&v.trailClock>=v.trailLatency))){v.trailClock=0;v.trails.push_back({CGImageRetain(image),transform});while(int(v.trails.size())>v.trailMax){CGImageRelease(v.trails.front().image);v.trails.erase(v.trails.begin());}}
    CGContextRestoreGState(context);CGImageRelease(image);
}
CGImageRef renderTexts(HSQUIRRELVM vm,CGImageRef background,int width,int height,const std::string &surface){
    auto space=CGColorSpaceCreateWithName(kCGColorSpaceSRGB);auto context=CGBitmapContextCreate(nullptr,width,height,8,0,space,kCGImageAlphaPremultipliedLast);CGColorSpaceRelease(space);if(!context)throw std::runtime_error("Cannot allocate text render target");if(background)CGContextDrawImage(context,CGRectMake(0,0,width,height),background);
    auto registry=tn_texts(vm);std::stable_sort(registry.begin(),registry.end(),[](void *a,void *b){return static_cast<Text *>(a)->priority<static_cast<Text *>(b)->priority;});
    try{for(auto p:registry){auto &v=*static_cast<Text *>(p);if(surface.empty()){if(!v.surface.empty()&&tn_surface_exists(vm,v.surface.c_str()))continue;}else if(v.surface!=surface)continue;drawText(vm,context,v,width,height);}}catch(...){CGContextRelease(context);throw;}
    auto image=CGBitmapContextCreateImage(context);CGContextRelease(context);return image;
}
}
CGImageRef tn_render_texts(HSQUIRRELVM vm,CGImageRef background,int width,int height){return renderTexts(vm,background,width,height,"");}
CGImageRef tn_render_surface_texts(HSQUIRRELVM vm,CGImageRef background,int width,int height,const char *name){return renderTexts(vm,background,width,height,name);}

void tn_rename_text(HSQUIRRELVM vm, SQInteger index, const char *name) {
    SQUserPointer pointer = nullptr;
    if (SQ_SUCCEEDED(sq_getinstanceup(vm, index, &pointer, &textTag)) && pointer) static_cast<Text *>(pointer)->tag = name;
}
void tn_describe_texts(HSQUIRRELVM vm, std::string &out) {
    char line[640]; int index = 0;
    for (auto pointer : tn_texts(vm)) {
        auto &value = *static_cast<Text *>(pointer);
        std::string preview = value.value.substr(0, 48);
        for (auto &c : preview) if (c == '\n' || c == '\r') c = '|';
        snprintf(line, sizeof(line), "text %d x=%.1f y=%.1f fw=%.1f fh=%.1f a=%.2f pri=%d erased=%d len=%zu [%s] tag=[%s]\n",
            index++, value.x, value.y, value.width, value.height, value.alpha, value.priority,
            (int)value.erased, value.value.size(), preview.c_str(), value.tag.c_str());
        out += line;
    }
}

bool tn_text_visual_state(HSQUIRRELVM vm,SQInteger index,TNVisualState &a){
    SQUserPointer p=nullptr;if(SQ_FAILED(sq_getinstanceup(vm,index,&p,&textTag))||!p)return false;auto &v=*static_cast<Text *>(p);a.native();
    a.fields(v.tag,v.value,v.font,v.rubyFont,v.surface,v.x,v.y,v.width,v.height,v.alpha,v.timeScale,v.scaleX,v.scaleY,v.rotX,v.rotY,v.rotZ,v.centerX,v.centerY,v.pivotX,v.pivotY,v.originX,v.originY,v.blend,v.type,v.priority,v.rowSpace,v.pitchSpace,v.erased,v.antialias,v.colors,v.colorTracks,v.shadowColors,v.shadowTracks,v.effects,v.wipe,v.wipeFile,v.wipeSoftness,v.shakePower,v.shakePeriod,v.randomShake,v.filtering,v.rubyOffset,v.rubyMargin,v.rubyAlpha,v.shadowX,v.shadowY,v.shadowBlur,v.shadowAlpha,v.shadowExponent,v.shadowType,v.trailMax,v.trailAlpha,v.trailLatency,v.trailClock,v.trailBehind,v.link,v.mask);
    a.fields(v.fadeFrom,v.fadeTarget,v.fadeDuration,v.fadeElapsed,v.fadeTempo,v.moveFromX,v.moveFromY,v.moveTargetX,v.moveTargetY,v.moveDuration,v.moveElapsed,v.moveTempo,v.scaleFromX,v.scaleFromY,v.scaleTargetX,v.scaleTargetY,v.scaleDuration,v.scaleElapsed,v.scaleTempo,v.rotFrom,v.rotTarget,v.rotDuration,v.rotElapsed,v.rotTempo,v.path,v.pathDuration,v.pathElapsed,v.pathTempo,v.typingSpeed,v.minTypingTime,v.maxTypingTime,v.typingThreshold,v.typingTimer,v.typing,v.typeFrom,v.typeTotal);
    for(auto list:{&v.characterColors,&v.rubyColors}){uint32_t count=uint32_t(list->size());a.field(count);if(count>4096)throw std::runtime_error("Character colour state limit exceeded");if(a.loading)list->resize(count);for(auto &style:*list)a.fields(style.start,style.slot,style.color);}
    if(v.width<0||v.width>16384||v.height<0||v.height>16384||v.blend<0||v.blend>5||v.trailMax<0||v.trailMax>64)throw std::runtime_error("Invalid text visual state");
    if(a.revision>=2)a.fields(v.shakeInterpolation,v.shakeBeatTempo);
    a.image(v.wipeImage);
    if(a.loading){if(v.face)CFRelease(v.face);v.face=nullptr;if(!v.font.empty())v.face=tn_copy_font(vm,v.font.c_str(),v.antialias);if(v.rubyFace)CFRelease(v.rubyFace);v.rubyFace=nullptr;if(!v.rubyFont.empty())v.rubyFace=tn_copy_font(vm,v.rubyFont.c_str(),v.antialias);for(auto &t:v.trails)CGImageRelease(t.image);v.trails.clear();}
    uint32_t count=uint32_t(v.trails.size());a.field(count);if(count>64)throw std::runtime_error("Text trail state limit exceeded");
    for(uint32_t i=0;i<count;++i){CGImageRef image=a.loading?nullptr:v.trails[i].image;CGAffineTransform t=a.loading?CGAffineTransformIdentity:v.trails[i].transform;a.fields(t.a,t.b,t.c,t.d,t.tx,t.ty);a.image(image);if(a.loading)v.trails.push_back({image,t});}
    return true;
}
