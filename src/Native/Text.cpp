#include <squirrel.h>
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
    double typingSpeed = 0, minTypingTime = 0, maxTypingTime = 0, typingThreshold = 0, typingTimer = 0;
    int type = 0, priority = 0, rowSpace = 0, pitchSpace = 0;
    bool erased = false, antialias = true;
    std::array<std::array<double, 3>, 6> colors {{{{1,1,1}},{{1,1,1}},{{1,1,1}},{{1,1,1}},{{1,1,1}},{{1,1,1}}}};
    CTFontRef face = nullptr;
    ~Text() {
        registry->erase(std::remove(registry->begin(), registry->end(), this), registry->end());
        if (face) CFRelease(face);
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
    if (number(vm, index) != 0 || integer(vm, index + 1) != 0) throw std::runtime_error("Timed text actions are not implemented");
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
SQInteger setRubyFont(HSQUIRRELVM vm) { args(vm, 1); string(vm, 2); return 0; }
SQInteger setShadow(HSQUIRRELVM vm) { args(vm, 4); for (int i = 2; i <= 5; ++i) number(vm, i); return 0; }
SQInteger setShadowShading(HSQUIRRELVM vm) { args(vm, 3); for (int i = 2; i <= 4; ++i) number(vm, i); return 0; }
SQInteger setColor(HSQUIRRELVM vm) {
    args(vm, 6); auto index = integer(vm, 2);
    if (index < -1 || index >= 6) throw std::runtime_error("Invalid text color index");
    std::array<double, 3> color {{number(vm, 3), number(vm, 4), number(vm, 5)}};
    for (auto channel : color) if (channel < 0 || channel > 1) throw std::runtime_error("Text color outside 0...1");
    immediate(vm, 6);
    if (index < 0) text(vm).colors.fill(color); else text(vm).colors[index] = color;
    return 0;
}
SQInteger create(HSQUIRRELVM vm) { args(vm, 1); text(vm).value = string(vm, 2); sq_pushinteger(vm, 0); return 1; }
SQInteger print(HSQUIRRELVM vm) { args(vm, 1); text(vm).value += string(vm, 2); return 0; }
SQInteger clear(HSQUIRRELVM vm) { args(vm, 0); text(vm).value.clear(); return 0; }
SQInteger pushAll(HSQUIRRELVM vm) { args(vm, 0); text(vm); return 0; }
SQInteger resetPath(HSQUIRRELVM vm) { args(vm, 0); text(vm); return 0; }
SQInteger beginType(HSQUIRRELVM vm) { args(vm, 1); integer(vm, 2); return 0; }
SQInteger isTyping(HSQUIRRELVM vm) { args(vm, 0); text(vm); sq_pushbool(vm, SQFalse); return 1; }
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
SQInteger setTypingTimer(HSQUIRRELVM vm) { args(vm, 1); text(vm).typingTimer = typingValue(vm); return 0; }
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
        auto bytes = CFStringCreateWithBytes(nullptr, reinterpret_cast<const UInt8 *>(value.value.data()), value.value.size(), kCFStringEncodingUTF8, false);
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
SQInteger inactive(HSQUIRRELVM vm) { args(vm, 0); text(vm); sq_pushbool(vm, SQFalse); return 1; }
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
    auto bytes = CFStringCreateWithBytes(nullptr, reinterpret_cast<const UInt8 *>(value.value.data()), value.value.size(), kCFStringEncodingUTF8, false);
    if (!bytes) throw std::runtime_error("Text is not valid UTF-8");
    // Code-point index, as CountTextLength reports, mapped to UTF-16 for Core Text.
    CFIndex points = 0, target = -1, targetUnits = 0, units = 0;
    const unsigned char *p = reinterpret_cast<const unsigned char *>(value.value.data());
    const unsigned char *end = p + value.value.size();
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
        {"setShadowColor", checked<setColor>}, {"getFontColor", checked<getFontColor>}, {"getCharacterRect", checked<getCharacterRect>}, {"create", checked<create>}, {"print", checked<print>}, {"clear", checked<clear>}, {"pushAll", checked<pushAll>},
        {"beginType", checked<beginType>}, {"resetType", checked<pushAll>}, {"resetSpline", checked<resetPath>}, {"resetBezier", checked<resetPath>},
        {"isTyping", checked<isTyping>}, {"setField", checked<setField>},
        {"setTypingSpeed", checked<setTypingSpeed>}, {"getTypingSpeed", checked<getTypingSpeed>},
        {"setMinTypingTime", checked<setMinTypingTime>}, {"getMinTypingTime", checked<getMinTypingTime>},
        {"setMaxTypingTime", checked<setMaxTypingTime>}, {"getMaxTypingTime", checked<getMaxTypingTime>},
        {"setTypingThreshold", checked<setTypingThreshold>}, {"setTypingTimer", checked<setTypingTimer>}, {"getTypingTimer", checked<getTypingTimer>},
        {"getFieldSize", checked<getFieldSize>}, {"setPitchSpace", checked<setPitchSpace>}, {"setRowSpace", checked<setRowSpace>},
        {"setRubyOffset", checked<oneInteger>}, {"setPriority", checked<priority>}, {"getPriority", checked<getPriority>}, {"setErase", checked<erase>},
        {"getErase", checked<getErase>}, {"move", checked<move>}, {"getMove", checked<getMove>}, {"scale", checked<scale>}, {"getScale", checked<getScale>},
        {"rotate", checked<rotate>}, {"getRotate", checked<getRotate>}, {"getSize", checked<getSize>},
        {"isMoving", checked<isMoving>}, {"isScaling", checked<isScaling>}, {"isRotating", checked<isRotating>}, {"isTransitioning", checked<inactive>}, {"isShaking", checked<inactive>},
        {"setCenter", checked<setCenter>}, {"setPivot", checked<setPivot>}, {"setOriginCoord", checked<setOriginCoord>}, {"setBlendMode", checked<setBlendMode>},
        {"setTimeScale", checked<timeScale>}, {"getString", checked<getString>},
        {"fade", checked<fade>}, {"getFade", checked<getFade>}, {"isFading", checked<isFading>}, {"getFadeTimer", checked<getFadeTimer>}, {"setFadeTimer", checked<setFadeTimer>}
    };
    for (auto method : methods) { sq_pushstring(vm, method.name, -1); sq_newclosure(vm, method.function, 0); sq_newslot(vm, -3, SQFalse); }
    tn_add_state_fallbacks(vm);
    sq_newslot(vm, -3, SQFalse); sq_pop(vm, 1);
}

void tn_advance_texts(HSQUIRRELVM vm, double seconds) {
    for (auto pointer : tn_texts(vm)) {
        auto &value = *static_cast<Text *>(pointer);
        if (value.fadeElapsed < value.fadeDuration) {
            value.fadeElapsed = std::min(value.fadeDuration, value.fadeElapsed + seconds * 1000 * value.timeScale);
            value.alpha = value.fadeFrom + (value.fadeTarget - value.fadeFrom) * tempoProgress(value.fadeTempo, value.fadeElapsed / value.fadeDuration);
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

CGImageRef tn_render_texts(HSQUIRRELVM vm, CGImageRef background, int width, int height) {
    auto space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    auto context = CGBitmapContextCreate(nullptr, width, height, 8, 0, space, kCGImageAlphaPremultipliedLast); CGColorSpaceRelease(space);
    if (!context) throw std::runtime_error("Cannot allocate text render target");
    CGContextDrawImage(context, CGRectMake(0, 0, width, height), background);
    auto registry = tn_texts(vm);
    std::stable_sort(registry.begin(), registry.end(), [](void *a, void *b) { return static_cast<Text *>(a)->priority < static_cast<Text *>(b)->priority; });
    for (auto pointer : registry) {
        auto &value = *static_cast<Text *>(pointer);
        if (value.erased || value.value.empty() || !value.face) continue;
        auto string = CFStringCreateWithBytes(nullptr, reinterpret_cast<const UInt8 *>(value.value.data()), value.value.size(), kCFStringEncodingUTF8, false);
        if (!string) { CGContextRelease(context); throw std::runtime_error("Text is not valid UTF-8"); }
        auto color = CGColorCreateGenericRGB(value.colors[0][0], value.colors[0][1], value.colors[0][2], value.alpha);
        const void *keys[] = {kCTFontAttributeName, kCTForegroundColorAttributeName}; const void *values[] = {value.face, color};
        auto attributes = CFDictionaryCreate(nullptr, keys, values, 2, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
        auto attributed = CFAttributedStringCreate(nullptr, string, attributes); auto framesetter = CTFramesetterCreateWithAttributedString(attributed);
        auto fieldWidth = value.width > 0 ? value.width : width - value.x, fieldHeight = value.height > 0 ? value.height : height - value.y;
        auto path = CGPathCreateWithRect(CGRectMake(value.x, height - value.y - fieldHeight, fieldWidth, fieldHeight), nullptr);
        auto frame = CTFramesetterCreateFrame(framesetter, CFRangeMake(0, 0), path, nullptr);
        CGContextSetTextMatrix(context, CGAffineTransformIdentity); CTFrameDraw(frame, context);
        CFRelease(frame); CGPathRelease(path); CFRelease(framesetter); CFRelease(attributed); CFRelease(attributes); CGColorRelease(color); CFRelease(string);
    }
    auto image = CGBitmapContextCreateImage(context); CGContextRelease(context); return image;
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
