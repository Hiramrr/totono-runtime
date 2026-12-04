#include "TotonoNative.h"
#include <CommonCrypto/CommonCryptor.h>
#include <CommonCrypto/CommonDigest.h>
#include <zstd.h>
#include <squirrel.h>
#include "VisualState.h"
#include <sqstdmath.h>
#include <cstring>
#include <cstdio>
#include <string>
#include <vector>
#include <set>
#include <cstdlib>
#include <CoreText/CoreText.h>
#include <map>
#include <new>
#include <chrono>
#include <ctime>
#include <stdexcept>
#include <array>
#include <cmath>
#include <algorithm>
#include <cerrno>
#include <unistd.h>

SQInteger tn_gamepad_state(HSQUIRRELVM vm);
int tn_screen_width(HSQUIRRELVM vm);
int tn_screen_height(HSQUIRRELVM vm);
SQInteger tn_button_state(HSQUIRRELVM vm);
SQRESULT tn_register_scene(HSQUIRRELVM vm);
void tn_register_file(HSQUIRRELVM vm);
void tn_cancel_pending_save(HSQUIRRELVM vm);
int tn_open_save_write(HSQUIRRELVM vm, const char *path);
std::string tn_graph_probe(HSQUIRRELVM vm);
int tn_graph_save_file(HSQUIRRELVM vm);
int tn_graph_load_file(HSQUIRRELVM vm);
void tn_register_sound(HSQUIRRELVM vm);
void tn_register_sprite(HSQUIRRELVM vm);
void tn_register_render_target(HSQUIRRELVM vm);
void tn_register_mask(HSQUIRRELVM vm);
void tn_register_text(HSQUIRRELVM vm);
void tn_describe_sprites(HSQUIRRELVM vm, std::string &out);
void tn_describe_texts(HSQUIRRELVM vm, std::string &out);
void tn_advance_sprites(HSQUIRRELVM vm, double seconds);
void tn_gamepad_update();
void tn_describe_sounds(HSQUIRRELVM vm, std::string &out);
void tn_advance_sounds(HSQUIRRELVM vm, double seconds);
void tn_advance_texts(HSQUIRRELVM vm, double seconds);
CGImageRef tn_render_sprites(HSQUIRRELVM vm, int width, int height);
CGImageRef tn_render_texts(HSQUIRRELVM vm, CGImageRef background, int width, int height);

void tn_update_sound_group(HSQUIRRELVM vm, const char *group, double volume);
void tn_update_sound_type(HSQUIRRELVM vm, int type, double volume);
struct VolumeFade { double value; double from; double target; double duration; double elapsed; int tempo; };
struct Context { std::string message; TNLoadScript loader; void *user; std::set<std::string> active; int width; int height; std::string saveRoot; std::string windowTitle; TNLoadScript resourceLoader; std::map<std::string, std::string> fontFiles; std::vector<void *> sprites; std::vector<void *> texts; std::array<uint8_t,256> keys; double mouseX; double mouseY; std::vector<void *> sounds; std::map<std::string,double> groupVolumes; std::map<int,double> typeVolumes; std::map<std::string,VolumeFade> groupFades; std::map<int,VolumeFade> typeFades; double frameSpeed; std::vector<void *> apps; std::string dump; std::string saveError; bool closing; std::vector<void *> cameras; TNEffects sceneEffects; bool sceneEffectsEnabled;double sceneEffectTimeScale;bool visualFileCallbacks;
    // Mware snapshot reference registry: creation-order sequence assigned by
    // CalcInstanceCreateOrder in game code, consumed by the snapshot walker
    // to emit stable per-instance order words (the trailing u32 of each INRE
    // section) and to resolve them on load.
    std::vector<SQInteger> referenceOrder;
    std::array<std::chrono::steady_clock::time_point, 256> keyDownAt; int modalDepth;
    // Display settings last applied by SQApp.applySystemConfig (or seeded by the host); the host resizes the window from them.
    int displayFullScreen; int displayFixedAspect; int displayWidth; int displayHeight; bool displaySeeded; unsigned displayRevision;
    // Web link requested by SystemCall, handed to the host once.
    std::string openURL; std::string takenURL;
    // SQApp.exit: the session finishes at the end of the current step and the host quits.
    bool exitRequested; bool rebootRequested;
    // SQApp.setCursorPosition: game coordinates the host should move the pointer to, once.
    bool cursorWarp; double cursorWarpX; double cursorWarpY; int cursorHidden;
    // Folder with the host's converted movies (name.mp4 plus optional name.m4a).
    std::string movieRoot;
    // Wheel notches: the host queues them, each frame shows the script one (+1 up, -1 down).
    int wheelPending; int wheel; };
template<typename Map, typename Update>
static void advanceVolumeFades(Map &fades, double ms, Update update) {
    for (auto it = fades.begin(); it != fades.end();) {
        auto &fade = it->second;
        if (fade.elapsed < fade.duration) {
            fade.elapsed = std::min(fade.duration, fade.elapsed + ms);
            double factor = fade.duration > 0 ? fade.elapsed / fade.duration : 1;
            // ponytail: same Axl/Dxl 0...60 easing approximation as sprites; exact curves need an engine capture.
            if (fade.tempo == 0 || fade.tempo == 4) { }
            else if (fade.tempo & 1) factor *= factor;
            else factor = 1 - (1 - factor) * (1 - factor);
            fade.value = fade.from + (fade.target - fade.from) * factor;
            update(it->first, fade.value);
        }
        if (fade.elapsed >= fade.duration) it = fades.erase(it); else ++it;
    }
}
static CTFontRef configuredFont(HSQUIRRELVM vm, const char *face, double size);
static char appTag;
std::vector<void *> &tn_apps(HSQUIRRELVM vm);
struct AppConfig {
    SQInteger fullScreen = 0, fixedAspect = 1, frameRate = 60, antiAlias = 0, degreeRatio = 0;
    SQInteger softFocus = 0, hdr = 0, dof = 0, toneMapping = 0, shadowQuality = 0;
    SQInteger useShadow = 0, selfShadow = 0, pointLight = 0, screenW = 0, screenH = 0;
};
struct AppState {
    std::vector<void *> *registry = nullptr;
    AppConfig config;
    std::chrono::steady_clock::time_point started = std::chrono::steady_clock::now();
    std::map<std::string, CTFontRef> fonts;
    std::set<std::string> soundGroups;
    std::set<std::string> fontsWithoutAntialiasing;
    ~AppState() {
        if (registry) registry->erase(std::remove(registry->begin(), registry->end(), this), registry->end());
        for (const auto &entry : fonts) CFRelease(entry.second);
    }
};
CTFontRef tn_copy_font(HSQUIRRELVM vm, const char *alias, bool &antialias) {
    auto &apps = tn_apps(vm);
    for (auto it = apps.rbegin(); it != apps.rend(); ++it) {
        auto &app = *static_cast<AppState *>(*it);
        auto found = app.fonts.find(alias);
        if (found == app.fonts.end()) continue;
        antialias = !app.fontsWithoutAntialiasing.count(alias);
        return static_cast<CTFontRef>(CFRetain(found->second));
    }
    throw std::runtime_error(std::string("Text font is not loaded: ") + alias);
}
static SQInteger releaseApp(SQUserPointer pointer, SQInteger) { delete static_cast<AppState *>(pointer); return 0; }
static SQInteger appConstructor(HSQUIRRELVM vm) {
    const SQChar *name = nullptr;
    if (sq_gettop(vm) != 2 || SQ_FAILED(sq_getstring(vm, 2, &name)) || sq_getsize(vm, 2) != 3 || strcmp(name, "App"))
        return sq_throwerror(vm, "SQApp supports only the observed App instance name");
    SQUserPointer existing = nullptr;
    if (SQ_FAILED(sq_getinstanceup(vm, 1, &existing, &appTag)) || existing)
        return sq_throwerror(vm, "Invalid or already initialized SQApp instance");
    auto *app = new (std::nothrow) AppState;
    if (!app) return sq_throwerror(vm, "SQApp allocation failed");
    app->registry = &tn_apps(vm); app->registry->push_back(app);
    auto &context = *static_cast<Context *>(sq_getforeignptr(vm));
    if (context.displaySeeded) {
        app->config.fullScreen = context.displayFullScreen; app->config.fixedAspect = context.displayFixedAspect;
        app->config.screenW = context.displayWidth; app->config.screenH = context.displayHeight;
    }
    sq_setinstanceup(vm, 1, app); sq_setreleasehook(vm, 1, releaseApp);
    return 0;
}
static SQInteger loadSystemFont(HSQUIRRELVM vm) {
    SQUserPointer pointer = nullptr;
    const SQChar *alias = nullptr, *face = nullptr;
    SQInteger size, weight, charset, vertical, noAA;
    if (sq_gettop(vm) != 8 || SQ_FAILED(sq_getinstanceup(vm, 1, &pointer, &appTag)) || !pointer ||
        SQ_FAILED(sq_getstring(vm, 2, &alias)) || SQ_FAILED(sq_getstring(vm, 3, &face)) ||
        SQ_FAILED(sq_getinteger(vm, 4, &size)) || SQ_FAILED(sq_getinteger(vm, 5, &weight)) ||
        SQ_FAILED(sq_getinteger(vm, 6, &charset)) || SQ_FAILED(sq_getinteger(vm, 7, &vertical)) ||
        SQ_FAILED(sq_getinteger(vm, 8, &noAA)))
        return sq_throwerror(vm, "SQApp.loadSystemFont expects alias, face and five integers");
    if (!*alias || sq_getsize(vm, 2) > 256 || strlen(alias) != (size_t)sq_getsize(vm, 2) || size <= 0 || size > 512)
        return sq_throwerror(vm, "Invalid font alias or size");
    if (strlen(face) != (size_t)sq_getsize(vm, 3) || weight < 100 || weight > 900 ||
        (charset != 10 && charset != -1) || vertical != 0 || (noAA != 0 && noAA != 1))
        return sq_throwerror(vm, "Unsupported font weight, charset or orientation");
    auto *app = static_cast<AppState *>(pointer);
    if (app->fonts.size() >= 128 && !app->fonts.count(alias)) return sq_throwerror(vm, "System font limit reached");
    CTFontRef font = nullptr;
    try { font = configuredFont(vm, face, size); }
    catch (const std::exception &error) { return sq_throwerror(vm, error.what()); }
    if (!font && !strcmp(face, "ＭＳ Ｐゴシック") && weight == 400 && charset == 10) {
        // ponytail: explicit macOS substitute for the Windows startup face.
        font = CTFontCreateWithName(CFSTR("HiraginoSans-W3"), size, nullptr);
        CFStringRef resolved = font ? CTFontCopyPostScriptName(font) : nullptr;
        bool matches = resolved && CFEqual(resolved, CFSTR("HiraginoSans-W3"));
        if (resolved) CFRelease(resolved);
        if (!matches && font) { CFRelease(font); font = nullptr; }
    }
    if (!font) return sq_throwerror(vm, "Font face is not configured or unavailable");
    if (noAA) app->fontsWithoutAntialiasing.insert(alias); else app->fontsWithoutAntialiasing.erase(alias);
    auto found = app->fonts.find(alias);
    if (found != app->fonts.end()) { CFRelease(found->second); found->second = font; }
    else { app->fonts.emplace(alias, font); }
    return 0;
}
#define TOTONO_CONFIG_INT(NAME, FIELD) \
static SQInteger cfgSet##NAME(HSQUIRRELVM vm) { \
    SQUserPointer pointer = nullptr; SQInteger value; \
    if (sq_gettop(vm) != 2 || SQ_FAILED(sq_getinstanceup(vm, 1, &pointer, &appTag)) || !pointer || \
        sq_gettype(vm, 2) != OT_INTEGER || SQ_FAILED(sq_getinteger(vm, 2, &value))) \
        return sq_throwerror(vm, "Invalid " #NAME " value"); \
    static_cast<AppState *>(pointer)->config.FIELD = value; return 0; \
} \
static SQInteger cfgGet##NAME(HSQUIRRELVM vm) { \
    SQUserPointer pointer = nullptr; \
    if (sq_gettop(vm) != 1 || SQ_FAILED(sq_getinstanceup(vm, 1, &pointer, &appTag)) || !pointer) \
        return sq_throwerror(vm, "Invalid " #NAME " query"); \
    sq_pushinteger(vm, static_cast<AppState *>(pointer)->config.FIELD); return 1; \
}
TOTONO_CONFIG_INT(FullScreen, fullScreen)
TOTONO_CONFIG_INT(FixedAspect, fixedAspect)
TOTONO_CONFIG_INT(FrameRate, frameRate)
TOTONO_CONFIG_INT(AntiAliasType, antiAlias)
TOTONO_CONFIG_INT(SceneDegreeSizeRatio, degreeRatio)
TOTONO_CONFIG_INT(UseSoftFocus, softFocus)
TOTONO_CONFIG_INT(UseHDR, hdr)
TOTONO_CONFIG_INT(UseDOF, dof)
TOTONO_CONFIG_INT(UseToneMapping, toneMapping)
TOTONO_CONFIG_INT(ShadowQuality, shadowQuality)
TOTONO_CONFIG_INT(UseShadow, useShadow)
TOTONO_CONFIG_INT(UseSelfShadow, selfShadow)
TOTONO_CONFIG_INT(PointLightNum, pointLight)
static SQInteger cfgSetScreenSize(HSQUIRRELVM vm) {
    SQUserPointer pointer = nullptr; SQInteger width, height;
    if (sq_gettop(vm) != 3 || SQ_FAILED(sq_getinstanceup(vm, 1, &pointer, &appTag)) || !pointer ||
        sq_gettype(vm, 2) != OT_INTEGER || sq_gettype(vm, 3) != OT_INTEGER ||
        SQ_FAILED(sq_getinteger(vm, 2, &width)) || SQ_FAILED(sq_getinteger(vm, 3, &height)) ||
        width < 1 || width > 8192 || height < 1 || height > 8192)
        return sq_throwerror(vm, "Invalid screen size");
    // The host resizes the window when applySystemConfig publishes the stored size.
    static_cast<AppState *>(pointer)->config.screenW = width;
    static_cast<AppState *>(pointer)->config.screenH = height;
    return 0;
}
static SQInteger cfgGetScreenSize(HSQUIRRELVM vm) {
    SQUserPointer pointer = nullptr;
    if (sq_gettop(vm) != 1 || SQ_FAILED(sq_getinstanceup(vm, 1, &pointer, &appTag)) || !pointer)
        return sq_throwerror(vm, "Invalid screen size query");
    auto *app = static_cast<AppState *>(pointer);
    auto size = (app->config.screenW > 0 && app->config.screenH > 0)
        ? std::make_pair((double)app->config.screenW, (double)app->config.screenH)
        : std::make_pair((double)tn_screen_width(vm), (double)tn_screen_height(vm));
    sq_pushroottable(vm);
    sq_pushstring(vm, "SQMATH_RET_1", -1); sq_pushfloat(vm, size.first); sq_newslot(vm, -3, SQFalse);
    sq_pushstring(vm, "SQMATH_RET_2", -1); sq_pushfloat(vm, size.second); sq_newslot(vm, -3, SQFalse);
    sq_pop(vm, 1); return 0;
}
static SQInteger applySystemConfig(HSQUIRRELVM vm) {
    SQUserPointer pointer = nullptr;
    if (sq_gettop(vm) != 1 || SQ_FAILED(sq_getinstanceup(vm, 1, &pointer, &appTag)) || !pointer)
        return sq_throwerror(vm, "SQApp.applySystemConfig expects an initialized app and no arguments");
    const auto &config = static_cast<AppState *>(pointer)->config;
    auto &context = *static_cast<Context *>(sq_getforeignptr(vm));
    context.displayFullScreen = config.fullScreen != 0; context.displayFixedAspect = config.fixedAspect != 0;
    context.displayWidth = (int)config.screenW; context.displayHeight = (int)config.screenH;
    ++context.displayRevision;
    return 0;
}
static AppState *appState(HSQUIRRELVM vm, SQInteger arguments, const char *message) {
    SQUserPointer pointer = nullptr;
    if (sq_gettop(vm) != arguments + 1 || SQ_FAILED(sq_getinstanceup(vm, 1, &pointer, &appTag)) || !pointer) { sq_throwerror(vm, message); return nullptr; }
    return static_cast<AppState *>(pointer);
}
static SQInteger appExit(HSQUIRRELVM vm) {
    if (!appState(vm, 0, "SQApp.exit expects an initialized app and no arguments")) return SQ_ERROR;
    static_cast<Context *>(sq_getforeignptr(vm))->exitRequested = true; return 0;
}
static SQInteger setCursorPosition(HSQUIRRELVM vm) {
    SQInteger x, y;
    if (!appState(vm, 2, "SQApp.setCursorPosition expects x and y")) return SQ_ERROR;
    if (sq_gettype(vm, 2) != OT_INTEGER || sq_gettype(vm, 3) != OT_INTEGER || SQ_FAILED(sq_getinteger(vm, 2, &x)) || SQ_FAILED(sq_getinteger(vm, 3, &y)) ||
        x < -16384 || x > 16384 || y < -16384 || y > 16384) return sq_throwerror(vm, "Invalid cursor position");
    auto &context = *static_cast<Context *>(sq_getforeignptr(vm));
    // The scripts read the new position on the same frame, before the host has moved the real pointer.
    context.mouseX = x; context.mouseY = y; context.cursorWarp = true; context.cursorWarpX = x; context.cursorWarpY = y;
    return 0;
}
static SQInteger showCursor(HSQUIRRELVM vm) {
    SQInteger visible;
    if (!appState(vm, 1, "SQApp.showCursor expects one flag")) return SQ_ERROR;
    if (sq_gettype(vm, 2) != OT_INTEGER || SQ_FAILED(sq_getinteger(vm, 2, &visible))) return sq_throwerror(vm, "Invalid cursor flag");
    static_cast<Context *>(sq_getforeignptr(vm))->cursorHidden = visible == 0; return 0;
}
static SQInteger getCursor(HSQUIRRELVM vm) {
    if (!appState(vm, 0, "SQApp.getCursor expects no arguments")) return SQ_ERROR;
    sq_pushinteger(vm, 0); return 1;
}
// ponytail: whole-screen fades are composed by the scripts with sprites; these engine-level variants are validated and skipped.
static SQInteger fadeoutScreen(HSQUIRRELVM vm) {
    if (!appState(vm, 1, "SQApp.fadeoutScreen expects a duration")) return SQ_ERROR;
    if (sq_gettype(vm, 2) != OT_INTEGER) return sq_throwerror(vm, "Invalid fadeout duration"); return 0;
}
static SQInteger fadeoutColor(HSQUIRRELVM vm) {
    if (!appState(vm, 4, "SQApp.fadeoutColor expects a duration and a color")) return SQ_ERROR;
    for (int i = 2; i <= 5; ++i) { SQFloat value; if (SQ_FAILED(sq_getfloat(vm, i, &value)) || !std::isfinite(value)) return sq_throwerror(vm, "Invalid fadeout argument"); }
    return 0;
}
// Textures are decoded when a sprite is created, so preloading has nothing to hold.
static SQInteger textureHint(HSQUIRRELVM vm) {
    const SQChar *path = nullptr;
    if (!appState(vm, 1, "SQApp texture preloading expects a path")) return SQ_ERROR;
    if (SQ_FAILED(sq_getstring(vm, 2, &path)) || strlen(path) != (size_t)sq_getsize(vm, 2)) return sq_throwerror(vm, "Invalid texture path");
    sq_pushinteger(vm, 0); return 1;
}
// This host has no touch screen: every contact index reports the idle state, like getTouchContactNum's 0.
static SQInteger touchIndex(HSQUIRRELVM vm) {
    SQInteger index;
    if (!appState(vm, 1, "SQApp touch query expects a contact index")) return SQ_ERROR;
    if (sq_gettype(vm, 2) != OT_INTEGER || SQ_FAILED(sq_getinteger(vm, 2, &index)) || index < 0 || index > 63) return sq_throwerror(vm, "Invalid touch contact index");
    return 0;
}
static SQInteger touchZero(HSQUIRRELVM vm) { if (SQ_FAILED(touchIndex(vm))) return SQ_ERROR; sq_pushinteger(vm, 0); return 1; }
static SQInteger touchFalse(HSQUIRRELVM vm) { if (SQ_FAILED(touchIndex(vm))) return SQ_ERROR; sq_pushbool(vm, SQFalse); return 1; }
static SQInteger touchVector(HSQUIRRELVM vm) {
    if (SQ_FAILED(touchIndex(vm))) return SQ_ERROR;
    sq_pushroottable(vm);
    sq_pushstring(vm, "SQMATH_RET_1", -1); sq_pushfloat(vm, 0); sq_newslot(vm, -3, SQFalse);
    sq_pushstring(vm, "SQMATH_RET_2", -1); sq_pushfloat(vm, 0); sq_newslot(vm, -3, SQFalse);
    sq_pop(vm, 1); return 0;
}
static SQInteger cfgPreset(HSQUIRRELVM vm) {
    SQUserPointer pointer = nullptr; SQInteger value;
    if (sq_gettop(vm) != 2 || SQ_FAILED(sq_getinstanceup(vm, 1, &pointer, &appTag)) || !pointer ||
        sq_gettype(vm, 2) != OT_INTEGER || SQ_FAILED(sq_getinteger(vm, 2, &value)))
        return sq_throwerror(vm, "Invalid preset index");
    // ponytail: preset bundles are not defined; per-value setters remain the source of truth.
    return 0;
}
static SQInteger defineSoundGroup(HSQUIRRELVM vm) {
    SQUserPointer pointer = nullptr;
    const SQChar *name = nullptr;
    if (sq_gettop(vm) != 2 || SQ_FAILED(sq_getinstanceup(vm, 1, &pointer, &appTag)) || !pointer ||
        SQ_FAILED(sq_getstring(vm, 2, &name)) || sq_getsize(vm, 2) < 1 || sq_getsize(vm, 2) > 256 ||
        strlen(name) != (size_t)sq_getsize(vm, 2))
        return sq_throwerror(vm, "SQApp.defineSoundGroup expects a name of 1 to 256 bytes without NUL");
    auto &groups = static_cast<AppState *>(pointer)->soundGroups;
    if (groups.size() >= 128 && !groups.count(name)) return sq_throwerror(vm, "Sound group limit reached");
    groups.insert(name);
    return 0;
}
static SQInteger setSoundGroupVolume(HSQUIRRELVM vm) {
    SQUserPointer pointer=nullptr; const char *name=nullptr; SQFloat volume,time; SQInteger tempo;
    if(sq_gettop(vm)!=5||SQ_FAILED(sq_getinstanceup(vm,1,&pointer,&appTag))||!pointer||
       SQ_FAILED(sq_getstring(vm,2,&name))||strlen(name)!=(size_t)sq_getsize(vm,2)||
       SQ_FAILED(sq_getfloat(vm,3,&volume))||SQ_FAILED(sq_getfloat(vm,4,&time))||SQ_FAILED(sq_getinteger(vm,5,&tempo)))
        return sq_throwerror(vm,"Invalid sound group volume arguments");
    if(!std::isfinite(volume)||volume<0||volume>1||!std::isfinite(time)||time<0||time>86400000||tempo<0||tempo>60) return sq_throwerror(vm,"Invalid sound group volume, time or tempo");
    if(!static_cast<AppState *>(pointer)->soundGroups.count(name))return sq_throwerror(vm,"Unknown sound group");
    auto &context = *static_cast<Context *>(sq_getforeignptr(vm));
    context.groupFades.erase(name);
    if(time==0) tn_update_sound_group(vm,name,volume);
    else {
        auto found = context.groupVolumes.find(name);
        VolumeFade fade; fade.value = fade.from = found == context.groupVolumes.end() ? 1 : found->second;
        fade.target = volume; fade.duration = time; fade.elapsed = 0; fade.tempo = tempo;
        context.groupFades[name] = fade;
    }
    return 0;
}
static SQInteger setSoundTypeVolume(HSQUIRRELVM vm) {
    SQUserPointer pointer=nullptr; SQInteger type,tempo; SQFloat volume,time;
    if(sq_gettop(vm)!=5||SQ_FAILED(sq_getinstanceup(vm,1,&pointer,&appTag))||!pointer||
       SQ_FAILED(sq_getinteger(vm,2,&type))||SQ_FAILED(sq_getfloat(vm,3,&volume))||
       SQ_FAILED(sq_getfloat(vm,4,&time))||SQ_FAILED(sq_getinteger(vm,5,&tempo)))return sq_throwerror(vm,"Invalid sound type volume arguments");
    if((type<0||type>5)&&type!=99)return sq_throwerror(vm,"Unsupported sound type");
    if(!std::isfinite(volume)||volume<0||volume>1||!std::isfinite(time)||time<0||time>86400000||tempo<0||tempo>60)return sq_throwerror(vm,"Invalid sound type volume, time or tempo");
    auto &context = *static_cast<Context *>(sq_getforeignptr(vm));
    context.typeFades.erase(type);
    if(time==0) tn_update_sound_type(vm,type,volume);
    else {
        auto found = context.typeVolumes.find(type);
        VolumeFade fade; fade.value = fade.from = found == context.typeVolumes.end() ? 1 : found->second;
        fade.target = volume; fade.duration = time; fade.elapsed = 0; fade.tempo = tempo;
        context.typeFades[type] = fade;
    }
    return 0;
}
static SQInteger getMilliTime(HSQUIRRELVM vm) {
    SQUserPointer pointer = nullptr;
    if (sq_gettop(vm) != 1 || SQ_FAILED(sq_getinstanceup(vm, 1, &pointer, &appTag)) || !pointer)
        return sq_throwerror(vm, "SQApp.getMilliTime expects an initialized app and no arguments");
    auto elapsed = std::chrono::steady_clock::now() - static_cast<AppState *>(pointer)->started;
    sq_pushinteger(vm, std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count());
    return 1;
}
static SQInteger getProductName(HSQUIRRELVM vm) {
    SQUserPointer pointer = nullptr;
    if (sq_gettop(vm) != 1 || SQ_FAILED(sq_getinstanceup(vm, 1, &pointer, &appTag)) || !pointer)
        return sq_throwerror(vm, "SQApp.getProductName expects an initialized app and no arguments");
    // ProductName in the supported edition's executable VERSIONINFO.
    sq_pushstring(vm, "You and Me and Her: A Love Story", -1); return 1;
}
static SQInteger getPlatformName(HSQUIRRELVM vm) {
    SQUserPointer pointer = nullptr;
    if (sq_gettop(vm) != 1 || SQ_FAILED(sq_getinstanceup(vm, 1, &pointer, &appTag)) || !pointer)
        return sq_throwerror(vm, "SQApp.getPlatformName expects an initialized app and no arguments");
    // ponytail: the scripts only branch on "Windows" (keyboard focus); report the actual host.
    sq_pushstring(vm, "macOS", -1); return 1;
}
int tn_show_message_box(const char *title, const char *body, unsigned type);
static SQInteger showMessageBox(HSQUIRRELVM vm) {
    SQUserPointer pointer = nullptr;
    const SQChar *title = nullptr, *body = nullptr; SQInteger type;
    if (sq_gettop(vm) != 4 || SQ_FAILED(sq_getinstanceup(vm, 1, &pointer, &appTag)) || !pointer ||
        SQ_FAILED(sq_getstring(vm, 2, &title)) || strlen(title) != (size_t)sq_getsize(vm, 2) || sq_getsize(vm, 2) > 4096 ||
        SQ_FAILED(sq_getstring(vm, 3, &body)) || strlen(body) != (size_t)sq_getsize(vm, 3) || sq_getsize(vm, 3) > 4096 ||
        sq_gettype(vm, 4) != OT_INTEGER || SQ_FAILED(sq_getinteger(vm, 4, &type)) || type < 0 || type > SQInteger(0xFFFFFFFF))
        return sq_throwerror(vm, "SQApp.showMessageBox expects title, body and a 32-bit type");
    auto &context = *static_cast<Context *>(sq_getforeignptr(vm));
    ++context.modalDepth;
    int result = tn_show_message_box(title, body, (unsigned)type);
    --context.modalDepth;
    sq_pushinteger(vm, result); return 1;
}
static SQInteger setCursor(HSQUIRRELVM vm) {
    SQUserPointer pointer = nullptr;
    SQInteger cursor;
    if (sq_gettop(vm) != 2 || SQ_FAILED(sq_getinstanceup(vm, 1, &pointer, &appTag)) || !pointer ||
        sq_gettype(vm, 2) != OT_INTEGER || SQ_FAILED(sq_getinteger(vm, 2, &cursor)))
        return sq_throwerror(vm, "SQApp.setCursor expects one integer cursor type");
    // ponytail: the OS cursor stays default; custom hand/arrow cursors need AppKit cursor handling.
    return 0;
}
static SQInteger clearFontCache(HSQUIRRELVM vm) {
    const SQChar *name = nullptr;
    if(sq_gettop(vm)!=2||SQ_FAILED(sq_getstring(vm,2,&name))||strlen(name)!=(size_t)sq_getsize(vm,2))return sq_throwerror(vm,"Font cache name must be a string without NUL");
    return 0;
}
static SQInteger appNoop(HSQUIRRELVM vm) {
    if(sq_gettop(vm)!=1)return sq_throwerror(vm,"SQApp operation expects no arguments");
    return 0;
}
static SQInteger setWindowTitle(HSQUIRRELVM vm);
static SQInteger getKeyState(HSQUIRRELVM vm);
static SQInteger isKeyDown(HSQUIRRELVM vm);
static SQInteger getMouseMove(HSQUIRRELVM vm);
static SQInteger getCursorPosition(HSQUIRRELVM vm);
static SQInteger getFrameSpeed(HSQUIRRELVM vm);
static SQInteger setMaxFrameTime(HSQUIRRELVM vm);
static SQInteger clearMouseInput(HSQUIRRELVM vm);
static SQInteger getMouseWheelState(HSQUIRRELVM vm);
template<int button> static SQInteger mouseState(HSQUIRRELVM vm);
// This macOS host supplies mouse/keyboard events and has no direct-touch contacts.
static SQInteger clearTouchInput(HSQUIRRELVM vm) {if(sq_gettop(vm)!=1)return sq_throwerror(vm,"clearTouchInput expects no arguments");return 0;}
static SQInteger touchCount(HSQUIRRELVM vm) {if(sq_gettop(vm)!=1)return sq_throwerror(vm,"getTouchContactNum expects no arguments");sq_pushinteger(vm,0);return 1;}
static SQInteger setCloseCallback(HSQUIRRELVM vm) {
    if(sq_gettop(vm)!=2 || (sq_gettype(vm,2)!=OT_CLOSURE && sq_gettype(vm,2)!=OT_NATIVECLOSURE)) return sq_throwerror(vm,"Close callback must be a function");
    sq_pushroottable(vm); sq_pushstring(vm,"_tnCloseCallback",-1); sq_push(vm,2); sq_newslot(vm,-3,SQFalse); sq_pop(vm,1); return 0;
}
void tn_add_state_fallbacks(HSQUIRRELVM vm);
static void registerApp(HSQUIRRELVM vm) {
    sq_pushroottable(vm); sq_pushstring(vm, "SQApp", -1); sq_newclass(vm, SQFalse);
    sq_settypetag(vm, -1, &appTag);
    sq_pushstring(vm, "constructor", -1); sq_newclosure(vm, appConstructor, 0); sq_newslot(vm, -3, SQFalse);
    sq_pushstring(vm, "loadSystemFont", -1); sq_newclosure(vm, loadSystemFont, 0); sq_newslot(vm, -3, SQFalse);
    sq_pushstring(vm, "clearFontCache", -1); sq_newclosure(vm, clearFontCache, 0); sq_newslot(vm, -3, SQFalse);
    sq_pushstring(vm, "saveSystemConfig", -1); sq_newclosure(vm, appNoop, 0); sq_newslot(vm, -3, SQFalse);
    sq_pushstring(vm, "loadSystemConfig", -1); sq_newclosure(vm, appNoop, 0); sq_newslot(vm, -3, SQFalse);
    sq_pushstring(vm, "setSoundTypeVolume", -1); sq_newclosure(vm, setSoundTypeVolume, 0); sq_newslot(vm, -3, SQFalse);
    sq_pushstring(vm, "setSoundGroupVolume", -1); sq_newclosure(vm, setSoundGroupVolume, 0); sq_newslot(vm, -3, SQFalse);
    sq_pushstring(vm, "defineSoundGroup", -1); sq_newclosure(vm, defineSoundGroup, 0); sq_newslot(vm, -3, SQFalse);
    sq_pushstring(vm, "getMilliTime", -1); sq_newclosure(vm, getMilliTime, 0); sq_newslot(vm, -3, SQFalse);
    sq_pushstring(vm, "getProductName", -1); sq_newclosure(vm, getProductName, 0); sq_newslot(vm, -3, SQFalse);
    sq_pushstring(vm, "getPlatformName", -1); sq_newclosure(vm, getPlatformName, 0); sq_newslot(vm, -3, SQFalse);
    sq_pushstring(vm, "setCursor", -1); sq_newclosure(vm, setCursor, 0); sq_newslot(vm, -3, SQFalse);
    sq_pushstring(vm, "showMessageBox", -1); sq_newclosure(vm, showMessageBox, 0); sq_newslot(vm, -3, SQFalse);
    sq_pushstring(vm, "setCloseCallback", -1); sq_newclosure(vm, setCloseCallback, 0); sq_newslot(vm, -3, SQFalse);
    sq_pushstring(vm, "getGamepadButtonState", -1); sq_newclosure(vm, tn_gamepad_state, 0); sq_newslot(vm, -3, SQFalse);
    sq_pushstring(vm, "isButtonDown", -1); sq_newclosure(vm, tn_button_state, 0); sq_newslot(vm, -3, SQFalse);
    sq_pushstring(vm, "isKeyDown", -1); sq_newclosure(vm, isKeyDown, 0); sq_newslot(vm, -3, SQFalse);
    sq_pushstring(vm, "clearTouchInput", -1); sq_newclosure(vm, clearTouchInput, 0); sq_newslot(vm, -3, SQFalse);
    sq_pushstring(vm, "getTouchContactNum", -1); sq_newclosure(vm, touchCount, 0); sq_newslot(vm, -3, SQFalse);
    sq_pushstring(vm, "clearMouseInput", -1); sq_newclosure(vm, clearMouseInput, 0); sq_newslot(vm, -3, SQFalse);
    sq_pushstring(vm, "getMouseWheelState", -1); sq_newclosure(vm, getMouseWheelState, 0); sq_newslot(vm, -3, SQFalse);
    sq_pushstring(vm, "getMouseButtonStateL", -1); sq_newclosure(vm, mouseState<1>, 0); sq_newslot(vm, -3, SQFalse);
    sq_pushstring(vm, "getMouseButtonStateR", -1); sq_newclosure(vm, mouseState<2>, 0); sq_newslot(vm, -3, SQFalse);
    sq_pushstring(vm, "setMaxFrameTime", -1); sq_newclosure(vm, setMaxFrameTime, 0); sq_newslot(vm, -3, SQFalse);
    sq_pushstring(vm, "getFrameSpeed", -1); sq_newclosure(vm, getFrameSpeed, 0); sq_newslot(vm, -3, SQFalse);
    sq_pushstring(vm, "getKeyState", -1); sq_newclosure(vm, getKeyState, 0); sq_newslot(vm, -3, SQFalse);
    sq_pushstring(vm, "getMouseMove", -1); sq_newclosure(vm, getMouseMove, 0); sq_newslot(vm, -3, SQFalse);
    sq_pushstring(vm, "getCursorPosition", -1); sq_newclosure(vm, getCursorPosition, 0); sq_newslot(vm, -3, SQFalse);
    sq_pushstring(vm, "setWindowTitle", -1); sq_newclosure(vm, setWindowTitle, 0); sq_newslot(vm, -3, SQFalse);
    sq_pushstring(vm, "setFullScreen", -1); sq_newclosure(vm, cfgSetFullScreen, 0); sq_newslot(vm, -3, SQFalse);
    sq_pushstring(vm, "isFullScreen", -1); sq_newclosure(vm, cfgGetFullScreen, 0); sq_newslot(vm, -3, SQFalse);
    sq_pushstring(vm, "setFrameRate", -1); sq_newclosure(vm, cfgSetFrameRate, 0); sq_newslot(vm, -3, SQFalse);
    sq_pushstring(vm, "getFrameRate", -1); sq_newclosure(vm, cfgGetFrameRate, 0); sq_newslot(vm, -3, SQFalse);
    struct Extra { const char *name; SQFUNCTION function; };
    for (auto extra : {Extra{"exit", appExit}, Extra{"setCursorPosition", setCursorPosition}, Extra{"showCursor", showCursor}, Extra{"getCursor", getCursor},
                       Extra{"fadeoutScreen", fadeoutScreen}, Extra{"fadeoutColor", fadeoutColor}, Extra{"loadTexture", textureHint}, Extra{"unloadTexture", textureHint},
                       Extra{"getTouchState", touchZero}, Extra{"getTouchTime", touchZero}, Extra{"isTouchMoving", touchFalse},
                       Extra{"getTouchMove", touchVector}, Extra{"getTouchPosition", touchVector}, Extra{"getTouchVelocity", touchVector}}) {
        sq_pushstring(vm, extra.name, -1); sq_newclosure(vm, extra.function, 0); sq_newslot(vm, -3, SQFalse);
    }
    sq_pushstring(vm, "applySystemConfig", -1); sq_newclosure(vm, applySystemConfig, 0); sq_newslot(vm, -3, SQFalse);
    sq_pushstring(vm, "applyPresetConfig", -1); sq_newclosure(vm, cfgPreset, 0); sq_newslot(vm, -3, SQFalse);
    sq_pushstring(vm, "setConfig_ScreenSize", -1); sq_newclosure(vm, cfgSetScreenSize, 0); sq_newslot(vm, -3, SQFalse);
    sq_pushstring(vm, "getConfig_ScreenSize", -1); sq_newclosure(vm, cfgGetScreenSize, 0); sq_newslot(vm, -3, SQFalse);
    sq_pushstring(vm, "setConfig_FullScreen", -1); sq_newclosure(vm, cfgSetFullScreen, 0); sq_newslot(vm, -3, SQFalse);
    sq_pushstring(vm, "getConfig_FullScreen", -1); sq_newclosure(vm, cfgGetFullScreen, 0); sq_newslot(vm, -3, SQFalse);
    sq_pushstring(vm, "setConfig_FixedAspect", -1); sq_newclosure(vm, cfgSetFixedAspect, 0); sq_newslot(vm, -3, SQFalse);
    sq_pushstring(vm, "getConfig_FixedAspect", -1); sq_newclosure(vm, cfgGetFixedAspect, 0); sq_newslot(vm, -3, SQFalse);
    sq_pushstring(vm, "setConfig_FrameRate", -1); sq_newclosure(vm, cfgSetFrameRate, 0); sq_newslot(vm, -3, SQFalse);
    sq_pushstring(vm, "getConfig_FrameRate", -1); sq_newclosure(vm, cfgGetFrameRate, 0); sq_newslot(vm, -3, SQFalse);
    sq_pushstring(vm, "setConfig_AntiAliasType", -1); sq_newclosure(vm, cfgSetAntiAliasType, 0); sq_newslot(vm, -3, SQFalse);
    sq_pushstring(vm, "getConfig_AntiAliasType", -1); sq_newclosure(vm, cfgGetAntiAliasType, 0); sq_newslot(vm, -3, SQFalse);
    sq_pushstring(vm, "setConfig_SceneDegreeSizeRatio", -1); sq_newclosure(vm, cfgSetSceneDegreeSizeRatio, 0); sq_newslot(vm, -3, SQFalse);
    sq_pushstring(vm, "getConfig_SceneDegreeSizeRatio", -1); sq_newclosure(vm, cfgGetSceneDegreeSizeRatio, 0); sq_newslot(vm, -3, SQFalse);
    sq_pushstring(vm, "setConfig_UseSoftFocus", -1); sq_newclosure(vm, cfgSetUseSoftFocus, 0); sq_newslot(vm, -3, SQFalse);
    sq_pushstring(vm, "getConfig_UseSoftFocus", -1); sq_newclosure(vm, cfgGetUseSoftFocus, 0); sq_newslot(vm, -3, SQFalse);
    sq_pushstring(vm, "setConfig_UseHDR", -1); sq_newclosure(vm, cfgSetUseHDR, 0); sq_newslot(vm, -3, SQFalse);
    sq_pushstring(vm, "getConfig_UseHDR", -1); sq_newclosure(vm, cfgGetUseHDR, 0); sq_newslot(vm, -3, SQFalse);
    sq_pushstring(vm, "setConfig_UseDOF", -1); sq_newclosure(vm, cfgSetUseDOF, 0); sq_newslot(vm, -3, SQFalse);
    sq_pushstring(vm, "getConfig_UseDOF", -1); sq_newclosure(vm, cfgGetUseDOF, 0); sq_newslot(vm, -3, SQFalse);
    sq_pushstring(vm, "setConfig_UseToneMapping", -1); sq_newclosure(vm, cfgSetUseToneMapping, 0); sq_newslot(vm, -3, SQFalse);
    sq_pushstring(vm, "getConfig_UseToneMapping", -1); sq_newclosure(vm, cfgGetUseToneMapping, 0); sq_newslot(vm, -3, SQFalse);
    sq_pushstring(vm, "setConfig_ShadowQuality", -1); sq_newclosure(vm, cfgSetShadowQuality, 0); sq_newslot(vm, -3, SQFalse);
    sq_pushstring(vm, "getConfig_ShadowQuality", -1); sq_newclosure(vm, cfgGetShadowQuality, 0); sq_newslot(vm, -3, SQFalse);
    sq_pushstring(vm, "setConfig_UseShadow", -1); sq_newclosure(vm, cfgSetUseShadow, 0); sq_newslot(vm, -3, SQFalse);
    sq_pushstring(vm, "getConfig_UseShadow", -1); sq_newclosure(vm, cfgGetUseShadow, 0); sq_newslot(vm, -3, SQFalse);
    sq_pushstring(vm, "setConfig_UseSelfShadow", -1); sq_newclosure(vm, cfgSetUseSelfShadow, 0); sq_newslot(vm, -3, SQFalse);
    sq_pushstring(vm, "getConfig_UseSelfShadow", -1); sq_newclosure(vm, cfgGetUseSelfShadow, 0); sq_newslot(vm, -3, SQFalse);
    sq_pushstring(vm, "setConfig_PointLightNum", -1); sq_newclosure(vm, cfgSetPointLightNum, 0); sq_newslot(vm, -3, SQFalse);
    sq_pushstring(vm, "getConfig_PointLightNum", -1); sq_newclosure(vm, cfgGetPointLightNum, 0); sq_newslot(vm, -3, SQFalse);
    sq_newslot(vm, -3, SQFalse); sq_pop(vm, 1);
}

int tn_aes(const uint8_t *data, size_t size, const uint8_t *key, const uint8_t *iv, uint8_t *out, size_t *out_size, int encrypt) {
    return CCCrypt(encrypt ? kCCEncrypt : kCCDecrypt, kCCAlgorithmAES, kCCOptionPKCS7Padding, key, 32, iv, data, size, out, *out_size, out_size);
}
int tn_zstd(const uint8_t *data, size_t size, uint8_t *out, size_t out_size) {
    size_t n = ZSTD_decompress(out, out_size, data, size);
    return ZSTD_isError(n) || n != out_size ? -1 : 0;
}
size_t tn_zstd_compress_bound(size_t size) { return ZSTD_compressBound(size); }
size_t tn_zstd_compress(const uint8_t *data, size_t size, uint8_t *out, size_t out_size) {
    size_t n = ZSTD_compress(out, out_size, data, size, ZSTD_CLEVEL_DEFAULT);
    return ZSTD_isError(n) ? 0 : n;
}
// Diagnostics: with TOTONO_STUBS=1 the process lists, on exit, how often the scripts called engine methods that are
// accepted but not drawn yet. It tells which missing effect the game actually reaches.
static std::map<std::string,long> stubCalls;
void tn_note_stub(HSQUIRRELVM vm, const char *kind) {
    static const bool enabled = getenv("TOTONO_STUBS") != nullptr;
    if (!enabled) return;
    static bool hooked = false;
    if (!hooked) { hooked = true; atexit([] { for (auto &entry : stubCalls) fprintf(stderr, "STUB %s %ld\n", entry.first.c_str(), entry.second); }); }
    SQStackInfos info; std::string name = kind;
    if (SQ_SUCCEEDED(sq_stackinfos(vm, 0, &info)) && info.funcname) name += std::string(".") + info.funcname;
    ++stubCalls[name];
}
void tn_sha256(const uint8_t *data, size_t size, uint8_t *out) { CC_SHA256(data, (CC_LONG)size, out); }
static int mouseKey(int button) { return button == 1 ? 251 : button == 2 ? 252 : 253; }
static SQInteger clearMouseInput(HSQUIRRELVM vm) {
    if(sq_gettop(vm)!=1)return sq_throwerror(vm,"clearMouseInput expects no arguments");
    auto &keys=static_cast<Context *>(sq_getforeignptr(vm))->keys;
    for(auto button:{1,2,4}) { auto index = mouseKey(button); if(keys[index]==1)keys[index]=2;else if(keys[index]==3)keys[index]=0;else if(keys[index]==4)keys[index]=3;}return 0;
}
static SQInteger getMouseWheelState(HSQUIRRELVM vm) {
    if(sq_gettop(vm)!=1)return sq_throwerror(vm,"getMouseWheelState expects no arguments");
    // MOUSE_INPUT_STATE_WHEEL_SPIN_UP 6, _DOWN 5, _STATIC 4.
    auto wheel=static_cast<Context *>(sq_getforeignptr(vm))->wheel;
    sq_pushinteger(vm,wheel>0?6:wheel<0?5:4);return 1;
}
template<int button> static SQInteger mouseState(HSQUIRRELVM vm) {
    if(sq_gettop(vm)!=1)return sq_throwerror(vm,"Mouse state expects no arguments");
    const int values[]={0,2,3,1,2};sq_pushinteger(vm,values[static_cast<Context *>(sq_getforeignptr(vm))->keys[mouseKey(button)]]);return 1;
}
static SQInteger setMaxFrameTime(HSQUIRRELVM vm) {
    SQFloat value;
    if(sq_gettop(vm)!=2||SQ_FAILED(sq_getfloat(vm,2,&value))||!std::isfinite(value)||(value<0&&value!=-1))return sq_throwerror(vm,"Invalid maximum frame time");
    return 0;
}
static SQInteger getFrameSpeed(HSQUIRRELVM vm) {
    if(sq_gettop(vm)!=1)return sq_throwerror(vm,"getFrameSpeed expects no arguments");
    sq_pushfloat(vm,static_cast<Context *>(sq_getforeignptr(vm))->frameSpeed);return 1;
}
static SQInteger getKeyState(HSQUIRRELVM vm) {
    SQInteger key;
    if (sq_gettop(vm)!=2 || sq_gettype(vm,2)!=OT_INTEGER || SQ_FAILED(sq_getinteger(vm,2,&key)) || key<0 || key>255)
        return sq_throwerror(vm,"Key code must be an integer in 0...255");
    auto state=static_cast<Context *>(sq_getforeignptr(vm))->keys[key];sq_pushinteger(vm,state==4?1:state); return 1;
}
static SQInteger isKeyDown(HSQUIRRELVM vm) {
    SQInteger key, hold;
    if (sq_gettop(vm)!=3 || sq_gettype(vm,2)!=OT_INTEGER || sq_gettype(vm,3)!=OT_INTEGER ||
        SQ_FAILED(sq_getinteger(vm,2,&key)) || SQ_FAILED(sq_getinteger(vm,3,&hold)) || key<0 || key>255 || hold<0 || hold>86400000)
        return sq_throwerror(vm,"Key code must be an integer in 0...255 with a hold time in 0...86400000 ms");
    auto &context = *static_cast<Context *>(sq_getforeignptr(vm));
    auto state = context.keys[key];
    bool down = state == 1 || state == 2;
    // ponytail: hold duration from the last down edge; rewrite with repeat counters if the engine samples faster than frames.
    auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - context.keyDownAt[key]).count();
    sq_pushbool(vm, down && elapsed >= hold ? SQTrue : SQFalse); return 1;
}
static SQInteger getMouseMove(HSQUIRRELVM vm) {
    if (sq_gettop(vm) != 1) return sq_throwerror(vm, "getMouseMove expects no arguments");
    auto &context = *static_cast<Context *>(sq_getforeignptr(vm));
    sq_pushroottable(vm);
    sq_pushstring(vm, "SQMATH_RET_1", -1); sq_pushfloat(vm, context.mouseX); sq_newslot(vm, -3, SQFalse);
    sq_pushstring(vm, "SQMATH_RET_2", -1); sq_pushfloat(vm, context.mouseY); sq_newslot(vm, -3, SQFalse);
    sq_pop(vm, 1); return 0;
}
static SQInteger getCursorPosition(HSQUIRRELVM vm) {
    // This host has no separate OS cursor tracking; the cursor is the tracked mouse position.
    if (sq_gettop(vm) != 1) return sq_throwerror(vm, "getCursorPosition expects no arguments");
    return getMouseMove(vm);
}
int tn_screen_width(HSQUIRRELVM vm) { return static_cast<Context *>(sq_getforeignptr(vm))->width; }
int tn_screen_height(HSQUIRRELVM vm) { return static_cast<Context *>(sq_getforeignptr(vm))->height; }
double tn_mouse_x(HSQUIRRELVM vm) { return static_cast<Context *>(sq_getforeignptr(vm))->mouseX; }
double tn_mouse_y(HSQUIRRELVM vm) { return static_cast<Context *>(sq_getforeignptr(vm))->mouseY; }
int tn_mouse_left(HSQUIRRELVM vm) {
    // ponytail: same Mware mouse numbering as mouseState (0 free, 1 released, 2 pressed, 3 held).
    static const int values[] = {0, 2, 3, 1, 2};
    return values[static_cast<Context *>(sq_getforeignptr(vm))->keys[251]];
}
std::map<int,double> &tn_type_volumes(HSQUIRRELVM vm) { return static_cast<Context *>(sq_getforeignptr(vm))->typeVolumes; }
std::vector<void *> &tn_sounds(HSQUIRRELVM vm) { return static_cast<Context *>(sq_getforeignptr(vm))->sounds; }
std::map<std::string,double> &tn_group_volumes(HSQUIRRELVM vm) { return static_cast<Context *>(sq_getforeignptr(vm))->groupVolumes; }
std::vector<void *> &tn_apps(HSQUIRRELVM vm) { return static_cast<Context *>(sq_getforeignptr(vm))->apps; }
std::vector<void *> &tn_sprites(HSQUIRRELVM vm) { return static_cast<Context *>(sq_getforeignptr(vm))->sprites; }
std::vector<void *> &tn_texts(HSQUIRRELVM vm) { return static_cast<Context *>(sq_getforeignptr(vm))->texts; }
const std::string &tn_movie_root(HSQUIRRELVM vm) { return static_cast<Context *>(sq_getforeignptr(vm))->movieRoot; }
const std::string &tn_save_root(HSQUIRRELVM vm) { return static_cast<Context *>(sq_getforeignptr(vm))->saveRoot; }
static SQInteger setWindowTitle(HSQUIRRELVM vm) {
    SQUserPointer pointer = nullptr; const SQChar *title = nullptr;
    if (sq_gettop(vm) != 2 || SQ_FAILED(sq_getinstanceup(vm, 1, &pointer, &appTag)) || !pointer ||
        SQ_FAILED(sq_getstring(vm, 2, &title)) || sq_getsize(vm, 2) > 4096 || strlen(title) != (size_t)sq_getsize(vm, 2))
        return sq_throwerror(vm, "SQApp.setWindowTitle expects a title of at most 4096 bytes without NUL");
    static_cast<Context *>(sq_getforeignptr(vm))->windowTitle = title;
    sq_pushinteger(vm, 0); return 1;
}
struct Input { const uint8_t *p; size_t size; size_t offset; };
static SQInteger readClosure(SQUserPointer ptr, SQUserPointer out, SQInteger count) {
    Input *in = static_cast<Input *>(ptr);
    if (count < 0 || (size_t)count > in->size - in->offset) return -1;
    memcpy(out, in->p + in->offset, count); in->offset += count; return count;
}
static SQRESULT loadScriptPayload(HSQUIRRELVM vm, Input &input, bool execute) {
    SQRESULT result = sq_readclosure(vm, readClosure, &input);
    if (SQ_SUCCEEDED(result) && input.offset < input.size) {
        result = sq_readclosure(vm, readClosure, &input);
        if (SQ_SUCCEEDED(result) && input.offset != input.size) return sq_throwerror(vm, "Unexpected script payload tail");
        if (SQ_SUCCEEDED(result) && execute) { sq_pushroottable(vm); result = sq_call(vm, 1, SQFalse, SQTrue); }
        if (SQ_SUCCEEDED(result)) sq_pop(vm, 1);
    }
    return result;
}
static SQInteger reportError(HSQUIRRELVM vm) {
    auto *message = &static_cast<Context *>(sq_getforeignptr(vm))->message;
    if (!message->empty()) return 0;
    const SQChar *detail = nullptr;
    if (SQ_SUCCEEDED(sq_getstring(vm, 2, &detail))) *message += detail;
    SQStackInfos info;
    for (SQInteger level = 1; SQ_SUCCEEDED(sq_stackinfos(vm, level, &info)); ++level) {
        *message += "\nScript: "; *message += info.source ? info.source : "?";
        *message += "\nLine: " + std::to_string(info.line);
        *message += "\nFunction: "; *message += info.funcname ? info.funcname : "?";
    }
    return 0;
}
static void compileError(HSQUIRRELVM vm, const SQChar *description, const SQChar *source, SQInteger line, SQInteger column) {
    auto *message = &static_cast<Context *>(sq_getforeignptr(vm))->message;
    *message = std::string(description) + "\nScript: " + source + "\nLine: " + std::to_string(line) + "\nColumn: " + std::to_string(column);
}
static SQInteger importScript(HSQUIRRELVM vm) {
    auto *context = static_cast<Context *>(sq_getforeignptr(vm));
    const SQChar *path = nullptr;
    if (sq_gettop(vm) != 2 || SQ_FAILED(sq_getstring(vm, 2, &path)) || strlen(path) != (size_t)sq_getsize(vm, 2))
        return sq_throwerror(vm, "Script import expects exactly one path without embedded NUL");
    if (context->active.size() >= 64 || !context->active.insert(path).second) return sq_throwerror(vm, "Recursive Import cycle or depth limit");
    // TOTONO_TRACE lists every imported script on stderr, to follow the story flow while diagnosing.
    static const bool trace = getenv("TOTONO_TRACE") != nullptr;
    if (trace) fprintf(stderr, "Import %s\n", path);
    char error[4096] = {}; size_t size = 0;
    uint8_t *bytes = context->loader(context->user, path, &size, error, sizeof(error));
    if (!bytes) {
        context->active.erase(path);
        // Translation overlays are optional: scripts without text (z9999) ship no lang/ file and the boot script imports one unconditionally.
        if (!strncmp(path, "lang/", 5) && !strncmp(error, "Missing game resource", 21)) return 0;
        return sq_throwerror(vm, error);
    }
    Input input {bytes, size, 0};
    SQRESULT result = loadScriptPayload(vm, input, true); free(bytes);
    if (SQ_SUCCEEDED(result)) { sq_pushroottable(vm); result = sq_call(vm, 1, SQFalse, SQTrue); }
    context->active.erase(path);
    if (SQ_FAILED(result)) return SQ_ERROR;
    return 0;
}
static SQInteger writeClosure(SQUserPointer user, SQUserPointer bytes, SQInteger count) {
    auto *buffer = static_cast<std::vector<uint8_t> *>(user);
    const uint8_t *p = static_cast<uint8_t *>(bytes);
    buffer->insert(buffer->end(), p, p + count); return count;
}
void tn_free(void *pointer) { free(pointer); }
uint8_t *tn_compile(const uint8_t *data, size_t size, size_t *compiled_size, char *error, size_t capacity) {
    HSQUIRRELVM vm = sq_open(1024); Context context {{}, nullptr, nullptr, {}, 0, 0};
    sq_setforeignptr(vm, &context); sq_setcompilererrorhandler(vm, compileError); sq_enabledebuginfo(vm, SQTrue);
    std::vector<uint8_t> output;
    SQRESULT result = sq_compilebuffer(vm, (const char *)data, size, "local-source.nut", SQTrue);
    if (SQ_SUCCEEDED(result)) result = sq_writeclosure(vm, writeClosure, &output);
    uint8_t *bytes = nullptr;
    if (SQ_SUCCEEDED(result)) { *compiled_size = output.size(); bytes = (uint8_t *)malloc(output.size()); if (bytes) memcpy(bytes, output.data(), output.size()); }
    if (capacity) { strncpy(error, context.message.c_str(), capacity - 1); error[capacity - 1] = 0; }
    sq_close(vm); return bytes;
}
static SQInteger getSavePathRoot(HSQUIRRELVM vm) {
    auto &root = static_cast<Context *>(sq_getforeignptr(vm))->saveRoot;
    if (sq_gettop(vm) != 1 || root.empty()) return sq_throwerror(vm, "Save root is not configured or arguments were supplied");
    sq_pushstring(vm, root.c_str(), root.size()); return 1;
}
// Squirrel's base print: the game's load error handler calls print(error) and would otherwise fail on the missing global.
static SQInteger printValue(HSQUIRRELVM vm) {
    if (sq_gettop(vm) < 2) return 0;
    sq_tostring(vm, 2);
    const SQChar *text = nullptr;
    if (SQ_SUCCEEDED(sq_getstring(vm, -1, &text))) {
        fputs(text, stderr); fputc('\n', stderr);
    }
    sq_pop(vm, 1);
    return 0;
}
static SQInteger screenWidth(HSQUIRRELVM vm) { sq_pushinteger(vm, static_cast<Context *>(sq_getforeignptr(vm))->width); return 1; }
static SQInteger screenHeight(HSQUIRRELVM vm) { sq_pushinteger(vm, static_cast<Context *>(sq_getforeignptr(vm))->height); return 1; }
static SQInteger randomInteger(HSQUIRRELVM vm) {
    SQInteger lower, upper;
    if(sq_gettop(vm)!=3||sq_gettype(vm,2)!=OT_INTEGER||sq_gettype(vm,3)!=OT_INTEGER||SQ_FAILED(sq_getinteger(vm,2,&lower))||SQ_FAILED(sq_getinteger(vm,3,&upper))||lower<-2147483648LL||upper>2147483647LL||lower>upper)
        return sq_throwerror(vm,"RandomI expects an ordered 32-bit integer range");
    auto span=uint64_t(int64_t(upper)-int64_t(lower))+1;
    if(span>UINT32_MAX)return sq_throwerror(vm,"RandomI range is too large");
    sq_pushinteger(vm,lower+arc4random_uniform(uint32_t(span)));return 1;
}
static SQInteger systemTime(HSQUIRRELVM vm) {
    if(sq_gettop(vm)!=1)return sq_throwerror(vm,"time expects no arguments");
    sq_pushinteger(vm,std::time(nullptr));return 1;
}
static SQInteger systemDate(HSQUIRRELVM vm) {
    SQInteger top = sq_gettop(vm);
    if(top!=1&&top!=2)return sq_throwerror(vm,"date expects no arguments or one timestamp");
    std::time_t stamp = std::time(nullptr);
    if(top==2) {
        SQInteger raw;
        if(sq_gettype(vm,2)!=OT_INTEGER||SQ_FAILED(sq_getinteger(vm,2,&raw)))return sq_throwerror(vm,"date timestamp must be an integer");
        stamp = (std::time_t)raw;
    }
    // ponytail: sqstdsystem shape (0-based month, wday 0=Sunday); local time like the original.
    std::tm parts{};
#if defined(_WIN32)
    if(localtime_s(&parts,&stamp))return sq_throwerror(vm,"date is out of range");
#else
    if(!localtime_r(&stamp,&parts))return sq_throwerror(vm,"date is out of range");
#endif
    sq_newtable(vm);
    struct Field {const char *name; int value;};
    const Field fields[]={{"year",parts.tm_year+1900},{"month",parts.tm_mon},{"day",parts.tm_mday},{"hour",parts.tm_hour},{"min",parts.tm_min},{"sec",parts.tm_sec},{"wday",parts.tm_wday},{"yday",parts.tm_yday}};
    for(auto field:fields) {
        sq_pushstring(vm,field.name,-1); sq_pushinteger(vm,field.value); sq_newslot(vm,-3,SQFalse);
    }
    return 1;
}
static SQInteger countTextLength(HSQUIRRELVM vm) {
    const SQChar *text = nullptr;
    if(sq_gettop(vm)!=2||SQ_FAILED(sq_getstring(vm,2,&text))||strlen(text)!=(size_t)sq_getsize(vm,2))
        return sq_throwerror(vm,"CountTextLength expects one string without NUL");
    // ponytail: UTF-8 code points drive the typewriter; stray bytes count once instead of throwing.
    SQInteger length=0;
    for(const unsigned char *p=(const unsigned char *)text;*p;++p) if((*p&0xC0)!=0x80) ++length;
    sq_newtable(vm);
    sq_pushstring(vm,"text",-1); sq_pushinteger(vm,length); sq_newslot(vm,-3,SQFalse);
    return 1;
}
static SQInteger formatString(HSQUIRRELVM vm) {
    SQInteger top = sq_gettop(vm);
    if (top < 2) return sq_throwerror(vm, "format expects a format string");
    const SQChar *fmt = nullptr;
    if (SQ_FAILED(sq_getstring(vm, 2, &fmt)) || strlen(fmt) != (size_t)sq_getsize(vm, 2))
        return sq_throwerror(vm, "format string must not contain NUL");
    // ponytail: minimal printf for the observed %s/%d/%02d/%% uses; vendor sqstdstring if wider specs appear.
    std::string out;
    SQInteger arg = 3;
    for (const char *p = fmt; *p; ++p) {
        if (*p != '%') { out += *p; continue; }
        if (!*++p) return sq_throwerror(vm, "dangling format specifier");
        if (*p == '%') { out += '%'; continue; }
        bool left = false, zero = false;
        while (*p == '-' || *p == '0') { if (*p == '-') left = true; else zero = true; ++p; }
        int width = 0;
        while (*p >= '0' && *p <= '9') { width = width * 10 + (*p - '0'); if (width > 1000) return sq_throwerror(vm, "format width too large"); ++p; }
        int precision = -1;
        if (*p == '.') { ++p; precision = 0; while (*p >= '0' && *p <= '9') { precision = precision * 10 + (*p - '0'); if (precision > 1000) return sq_throwerror(vm, "format precision too large"); ++p; } }
        char spec = *p;
        if (!spec) return sq_throwerror(vm, "dangling format specifier");
        if (arg > top) return sq_throwerror(vm, "not enough arguments for format");
        char buf[128];
        std::string chunk;
        if (spec == 's') {
            if (sq_gettype(vm, arg) == OT_STRING) { const SQChar *s = nullptr; sq_getstring(vm, arg, &s); chunk.assign(s, sq_getsize(vm, arg)); }
            else if (sq_gettype(vm, arg) == OT_INTEGER) { SQInteger v; sq_getinteger(vm, arg, &v); snprintf(buf, sizeof(buf), "%lld", (long long)v); chunk = buf; }
            else if (sq_gettype(vm, arg) == OT_FLOAT) { SQFloat v; sq_getfloat(vm, arg, &v); snprintf(buf, sizeof(buf), "%g", (double)v); chunk = buf; }
            else return sq_throwerror(vm, "format %s expects a string or number");
            if ((int)chunk.size() < width) chunk = left ? chunk + std::string(width - chunk.size(), ' ') : std::string(width - chunk.size(), ' ') + chunk;
        } else if (spec == 'd' || spec == 'i' || spec == 'u' || spec == 'o' || spec == 'x' || spec == 'X') {
            SQInteger v;
            if (sq_gettype(vm, arg) == OT_INTEGER) sq_getinteger(vm, arg, &v);
            else if (sq_gettype(vm, arg) == OT_FLOAT) { SQFloat f; sq_getfloat(vm, arg, &f); if (!std::isfinite(f)) return sq_throwerror(vm, "nonfinite format number"); v = (SQInteger)f; }
            else return sq_throwerror(vm, "format integer expects a number");
            std::string f = "%";
            if (left) f += "-"; else if (zero) f += "0";
            if (width) f += std::to_string(width);
            f += spec == 'u' ? "llu" : spec == 'o' ? "llo" : spec == 'x' ? "llx" : spec == 'X' ? "llX" : "lld";
            if (spec == 'u' || spec == 'o' || spec == 'x' || spec == 'X') snprintf(buf, sizeof(buf), f.c_str(), (unsigned long long)v);
            else snprintf(buf, sizeof(buf), f.c_str(), (long long)v);
            chunk = buf;
        } else if (spec == 'f' || spec == 'F' || spec == 'g' || spec == 'G' || spec == 'e' || spec == 'E') {
            SQFloat v;
            if (SQ_FAILED(sq_getfloat(vm, arg, &v)) || !std::isfinite((double)v)) return sq_throwerror(vm, "format float expects a number");
            std::string f = "%";
            if (left) f += "-"; else if (zero) f += "0";
            if (width) f += std::to_string(width);
            if (precision >= 0) f += "." + std::to_string(precision);
            f += spec;
            snprintf(buf, sizeof(buf), f.c_str(), (double)v);
            chunk = buf;
        } else if (spec == 'c') {
            SQInteger v;
            if (SQ_FAILED(sq_getinteger(vm, arg, &v)) || v < 0 || v > 255) return sq_throwerror(vm, "format %c expects a byte");
            chunk = (char)v;
        } else return sq_throwerror(vm, "unsupported format specifier");
        if (out.size() + chunk.size() > 65536) return sq_throwerror(vm, "formatted string too long");
        out += chunk;
        ++arg;
    }
    // Extra arguments are ignored, as in Squirrel's own format: a translated line may drop a placeholder
    // the script still fills (e2221 formats a patched string that no longer has its %s).
    sq_pushstring(vm, out.c_str(), out.size());
    return 1;
}
static SQInteger createReferenceTable(HSQUIRRELVM vm) {
    if (sq_gettop(vm) != 3) return sq_throwerror(vm, "CreateReferenceTable expects the instance creation order");
    // The game passes a factory closure plus the save-order array.
    // That array also carries plain tables/arrays (Backlog/Tips/Data...),
    // while CalcInstanceCreateOrder (SaveNutFunction.nut:219) tests
    // `instanceof` CCommand/CNutBase, which is strict in Squirrel 2.2.5 and
    // throws for non-instances. The function falls through to 100000 for
    // anything else (SaveNutFunction.nut:233), so record that default
    // without invoking the factory; real instances still go through it.
    if (sq_gettype(vm, 2) != OT_CLOSURE && sq_gettype(vm, 2) != OT_NATIVECLOSURE)
        return sq_throwerror(vm, "Reference factory must be a function");
    if (sq_gettype(vm, 3) != OT_ARRAY) return sq_throwerror(vm, "Reference order must be an array");
    SQInteger n = sq_getsize(vm, 3);
    if (n < 0 || n > 1000000) return sq_throwerror(vm, "Invalid reference order size");
    try {
        auto &order = static_cast<Context *>(sq_getforeignptr(vm))->referenceOrder;
        order.clear();
        order.reserve((size_t)n);
        for (SQInteger i = 0; i < n; ++i) {
            SQInteger base = sq_gettop(vm);
            sq_pushinteger(vm, i);
            if (SQ_FAILED(sq_get(vm, 3))) return sq_throwerror(vm, "Reference order must be a dense array");
            if (sq_gettype(vm, -1) != OT_INSTANCE) {
                order.push_back(100000);
                sq_settop(vm, base);
                continue;
            }
            // Stack: [..., instance]. Call factory(root, instance).
            sq_push(vm, 2);
            sq_pushroottable(vm);
            sq_push(vm, 4);
            if (SQ_FAILED(sq_call(vm, 2, SQTrue, SQTrue))) return SQ_ERROR;
            // Stack: [..., instance, result].
            SQInteger v = 0;
            if (sq_gettype(vm, -1) != OT_INTEGER || SQ_FAILED(sq_getinteger(vm, -1, &v))) {
                sq_settop(vm, base);
                return sq_throwerror(vm, "Reference order entries must be integers");
            }
            order.push_back(v);
            sq_settop(vm, base);
        }
    } catch (const std::exception &error) { return sq_throwerror(vm, error.what()); }
    sq_pushinteger(vm, 0); return 1;
}
static SQInteger clearReferenceTable(HSQUIRRELVM vm) {
    if (sq_gettop(vm) != 1) return sq_throwerror(vm, "ClearReferenceTable expects no arguments");
    static_cast<Context *>(sq_getforeignptr(vm))->referenceOrder.clear();
    sq_pushinteger(vm, 0); return 1;
}
static SQInteger serializeRootTable(HSQUIRRELVM vm) {
    if (sq_gettop(vm) != 4) return sq_throwerror(vm, "SerializeRootTable expects a file, a recreate callback and a reset callback");
    try {
        tn_graph_save_file(vm);
        // The graph is complete: errors caught inside the save callbacks no longer
        // mark the pending file as interrupted (see File::~File).
        sq_reseterror(vm);
        sq_pushinteger(vm, 0); return 1;
    } catch (const std::exception &error) {
        tn_cancel_pending_save(vm);
        static_cast<Context *>(sq_getforeignptr(vm))->saveError = error.what();
        return sq_throwerror(vm, error.what());
    }
}
void tn_record_save_failure(void *owner, const char *reason) {
    if (owner) static_cast<Context *>(owner)->saveError = reason;
}
// A save reached disk: earlier failures no longer describe the current state.
void tn_record_save_success(void *owner) {
    if (owner) static_cast<Context *>(owner)->saveError.clear();
}
bool tn_session_closing(void *owner) { return owner && static_cast<Context *>(owner)->closing; }
// Diagnostics for a failed load, kept inside the save folder and opened without following symlinks.
static void writeLoadError(HSQUIRRELVM vm, const char *reason) {
    auto &context = *static_cast<Context *>(sq_getforeignptr(vm));
    if (context.saveRoot.empty()) return;
    int fd = -1;
    try { fd = tn_open_save_write(vm, (context.saveRoot + "/load-error.txt").c_str()); } catch (...) { return; }
    std::string text = std::string(reason) + "\n--- script trace ---\n" + context.message;
    for (size_t written = 0; written < text.size();) {
        auto n = ::write(fd, text.data() + written, text.size() - written);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        written += size_t(n);
    }
    ::close(fd);
}
static SQInteger deserializeRootTable(HSQUIRRELVM vm) {
    if (sq_gettop(vm) != 5) return sq_throwerror(vm, "DeserializeRootTable expects a file, recreate, reset and error callbacks");
    try {
        tn_graph_load_file(vm);
        sq_pushinteger(vm, 0); return 1; // LoadVMState only resumes the game on 0, like SerializeRootTable's success value
    } catch (const std::exception &error) {
        writeLoadError(vm, error.what());
        return sq_throwerror(vm, error.what());
    }
}
static char cameraTag;
struct CameraState {
    std::vector<void *> *registry=nullptr; std::string name;
    double pos[3]={0,0,0},look[3]={0,0,1},up[3]={0,1,0},rot[3]={0,0,0},fov=60,aspect=0,nearClip=.01,farClip=1e9,orthoWidth=1024,orthoHeight=576,timeScale=1;
    bool fixedLook=false,ortho=false,scene=false; TNTrack motion,rotation;
    std::vector<std::array<double,3>> path; TNTrack pathClock;
    struct Frame {std::array<double,3> pos,rot;double fov,time,curve;};std::vector<Frame> timeline;bool timelineActive=false;
    TNTrack shakePower; double shakePeriod=17; bool randomShake=false;int shakeInterpolation=0,shakeBeatTempo=0;
};
static SQInteger releaseCamera(SQUserPointer pointer, SQInteger) { auto c=static_cast<CameraState *>(pointer);c->registry->erase(std::remove(c->registry->begin(),c->registry->end(),c),c->registry->end());delete c; return 0; }
static CameraState &camera(HSQUIRRELVM vm) {
    SQUserPointer pointer = nullptr;
    if (SQ_FAILED(sq_getinstanceup(vm, 1, &pointer, &cameraTag)) || !pointer) throw std::runtime_error("Invalid SQCamera instance");
    return *static_cast<CameraState *>(pointer);
}
static double camNumber(HSQUIRRELVM vm, int index) {
    SQFloat value;
    if ((sq_gettype(vm, index) != OT_FLOAT && sq_gettype(vm, index) != OT_INTEGER) || SQ_FAILED(sq_getfloat(vm, index, &value)) || !std::isfinite(value))
        throw std::runtime_error("Expected finite camera number");
    return value;
}
static void camVec3(HSQUIRRELVM vm, int index, double *out) { out[0] = camNumber(vm, index); out[1] = camNumber(vm, index + 1); out[2] = camNumber(vm, index + 2); }
static void camResults(HSQUIRRELVM vm, double x, double y, double z) {
    camera(vm); sq_pushroottable(vm);
    const char *names[] = {"SQMATH_RET_1", "SQMATH_RET_2", "SQMATH_RET_3"};
    double values[] = {x, y, z};
    for (int i = 0; i < 3; ++i) { sq_pushstring(vm, names[i], -1); sq_pushfloat(vm, values[i]); sq_newslot(vm, -3, SQFalse); }
    sq_pop(vm, 1);
}
static SQInteger camAction(HSQUIRRELVM vm) {
    const char *raw=nullptr;sq_getstring(vm,-1,&raw);std::string name=raw?raw:"";sq_pop(vm,1);auto &c=camera(vm);int n=int(sq_gettop(vm))-1;
    auto value=[&](int i){return camNumber(vm,i);};
    if(name=="setSceneCamera"){if(n!=0)throw std::runtime_error("Scene camera expects no arguments");for(auto p:static_cast<Context *>(sq_getforeignptr(vm))->cameras)static_cast<CameraState *>(p)->scene=false;c.scene=true;return 0;}
    TNTrack *track=(name=="isMoving"||name.find("Move")!=std::string::npos)?&c.motion:(name=="isRotating"||name.find("Rotate")!=std::string::npos)?&c.rotation:name.find("Shake")!=std::string::npos?&c.shakePower:&c.pathClock;
    if(name.compare(0,3,"get")==0){if(n!=0)throw std::runtime_error("Camera timer expects no arguments");sq_pushinteger(vm,track->elapsed);return 1;}
    if(name.compare(0,2,"is")==0){if(n!=0)throw std::runtime_error("Camera flag expects no arguments");sq_pushbool(vm,track->active());return 1;}
    if(name.find("Timer")!=std::string::npos){if(n!=1)throw std::runtime_error("Camera timer expects one number");auto ms=value(2);if(ms<0||ms>86400000)throw std::runtime_error("Invalid camera timer");track->seek(ms);tn_advance_cameras(vm,0);return 0;}
    if(name.compare(0,5,"reset")==0){if(n!=0)throw std::runtime_error("Camera path reset expects no arguments");c.motion.value={{c.pos[0],c.pos[1],c.pos[2]}};c.rotation.value={{c.rot[0],c.rot[1],c.rot[2]}};c.motion.duration=c.motion.elapsed=c.rotation.duration=c.rotation.elapsed=0;c.path.clear();c.timeline.clear();c.pathClock=TNTrack();c.timelineActive=false;return 0;}
    if(name=="setBezier3D"){if(n!=3)throw std::runtime_error("Camera path point expects three numbers");if(c.path.size()>=1024)throw std::runtime_error("Camera path limit reached");c.path.push_back({{value(2),value(3),value(4)}});return 0;}
    auto vector=[&](int index){std::array<double,3> out;for(int i=0;i<3;++i){sq_pushstring(vm,i==0?"x":i==1?"y":"z",-1);if(SQ_FAILED(sq_get(vm,index)))throw std::runtime_error("Missing camera vector component");out[i]=camNumber(vm,-1);sq_pop(vm,1);}return out;};
    if(name=="setTimeline"){
        if(n!=5||c.timeline.size()>=1024)throw std::runtime_error("Camera timeline expects position, rotation, fov, time and curve");
        CameraState::Frame frame{vector(2),vector(3),value(4),value(5),value(6)};
        if(frame.fov<=0||frame.fov>=180||frame.time<0||frame.time>86400000||frame.curve<0||frame.curve>1)throw std::runtime_error("Invalid camera timeline frame");
        c.timeline.push_back(frame);return 0;
    }
    if(name=="beginBezier"||name=="beginTimeline"){
        if(n!=2)throw std::runtime_error("Camera path expects duration and tempo");auto ms=value(2),curve=sq_gettype(vm,3)==OT_NULL?0:value(3);
        if(ms<0||ms>86400000||curve<0||curve>60||curve!=floor(curve))throw std::runtime_error("Invalid camera path timing");
        c.timelineActive=name=="beginTimeline";c.pathClock.value={{0,0,0}};c.pathClock.set({{1,0,0}},ms,int(curve));
        if(ms==0){if(!c.timelineActive&&!c.path.empty()){for(int i=0;i<3;++i)c.pos[i]=c.path.back()[i];c.motion.value={{c.pos[0],c.pos[1],c.pos[2]}};}tn_advance_cameras(vm,0);}return 0;
    }
    if(name.find("shake")!=std::string::npos||name.find("Shake")!=std::string::npos){
        std::array<double,3> start,end;int first=2;
        if(n==7){start=vector(2);end=vector(3);first=4;}
        else if(n==5){for(int v=0;v<2;++v)for(int i=0;i<3;++i){std::string key="SQMATH_V3_"+std::to_string(v+1)+"_"+(i==0?"X":i==1?"Y":"Z");sq_pushroottable(vm);sq_pushstring(vm,key.c_str(),-1);if(SQ_FAILED(sq_get(vm,-2)))throw std::runtime_error("Missing camera shake vector");(v?end:start)[i]=camNumber(vm,-1);sq_pop(vm,2);}}
        else throw std::runtime_error("Camera shake expects two vectors and five integers, or five integers with SQMATH vectors");
        auto period=value(first),interpolation=value(first+1),ms=value(first+2),curve=sq_gettype(vm,first+3)==OT_NULL?0:value(first+3),beat=sq_gettype(vm,first+4)==OT_NULL?0:value(first+4);
        if(period<1||ms<0||ms>86400000||curve<0||curve>60||interpolation<0||interpolation>60||beat<0||beat>60)throw std::runtime_error("Invalid camera shake timing");
        c.shakeInterpolation=int(interpolation);c.shakeBeatTempo=int(beat);c.shakePeriod=period;c.randomShake=name.find("random")!=std::string::npos;c.shakePower.value=start;c.shakePower.set(end,ms,int(curve));return 0;
    }
    throw std::runtime_error("Unknown camera action "+name);
}
template<SQFUNCTION function> SQInteger camChecked(HSQUIRRELVM vm) { try { return function(vm); } catch (const std::exception &error) { return sq_throwerror(vm, error.what()); } }
static SQInteger camConstruct(HSQUIRRELVM vm) {
    if (sq_gettop(vm) != 2) return sq_throwerror(vm, "SQCamera expects a name");
    const SQChar *name = nullptr;
    if (SQ_FAILED(sq_getstring(vm, 2, &name)) || !*name || sq_getsize(vm, 2) > 256 || strlen(name) != (size_t)sq_getsize(vm, 2))
        return sq_throwerror(vm, "Invalid camera name");
    SQUserPointer existing = nullptr;
    if (SQ_FAILED(sq_getinstanceup(vm, 1, &existing, &cameraTag)) || existing)
        return sq_throwerror(vm, "Camera already initialized");
    auto &registry=static_cast<Context *>(sq_getforeignptr(vm))->cameras;
    if(registry.size()>=128)return sq_throwerror(vm,"Camera limit reached");
    auto c=new CameraState;c->name=name;c->registry=&registry;registry.push_back(c);sq_setinstanceup(vm,1,c);sq_setreleasehook(vm,1,releaseCamera);
    return 0;
}
static SQInteger camCreate(HSQUIRRELVM vm, bool ortho) {
    if (sq_gettop(vm) != 5) return sq_throwerror(vm, "Camera create expects four numbers");
    try {
        auto &state = camera(vm);
        double values[4];
        for (int i = 0; i < 4; ++i) values[i] = camNumber(vm, i + 2);
        if(values[2]<=0||values[3]<=values[2])return sq_throwerror(vm,"Invalid camera clipping planes");
        state.nearClip=values[2];state.farClip=values[3];state.ortho=ortho;
        if (ortho) {state.orthoWidth=values[0];state.orthoHeight=values[1]; if (values[0] <= 0 || values[1] <= 0) return sq_throwerror(vm, "Ortho size must be positive"); state.aspect = values[0] / values[1]; }
        else { if (values[0] <= 0 || values[0]>=180 || values[1] <= 0) return sq_throwerror(vm, "Camera fov and aspect must be positive"); state.fov = values[0]; state.aspect = values[1]; }
        return 0;
    } catch (const std::exception &error) { return sq_throwerror(vm, error.what()); }
}
static SQInteger camCreatePersp(HSQUIRRELVM vm) { return camCreate(vm, false); }
static SQInteger camCreateOrtho(HSQUIRRELVM vm) { return camCreate(vm, true); }
static SQInteger camLook(HSQUIRRELVM vm) {
    if (sq_gettop(vm) != 4) return sq_throwerror(vm, "Camera vector expects three numbers");
    try { camVec3(vm, 2, camera(vm).look); return 0; }
    catch (const std::exception &error) { return sq_throwerror(vm, error.what()); }
}
static SQInteger camUp(HSQUIRRELVM vm) {
    if (sq_gettop(vm) != 4) return sq_throwerror(vm, "Camera vector expects three numbers");
    try { camVec3(vm, 2, camera(vm).up); return 0; }
    catch (const std::exception &error) { return sq_throwerror(vm, error.what()); }
}
static SQInteger camTeleport(HSQUIRRELVM vm) {
    SQInteger top = sq_gettop(vm);
    if (top != 4 && top != 6) return sq_throwerror(vm, "Camera move expects a position and optional time and tempo");
    try {
        auto &state = camera(vm);
        double target[3]; camVec3(vm, 2, target);
        double milliseconds=0;int curve=0;
        if (top == 6) {
            auto time = camNumber(vm, 5);
            SQInteger tempo;
            if (time < 0 || time > 86400000 || sq_gettype(vm, 6) != OT_INTEGER || SQ_FAILED(sq_getinteger(vm, 6, &tempo)) || tempo < 0 || tempo > 60)
                return sq_throwerror(vm, "Invalid camera move time or tempo");
            milliseconds=time;curve=int(tempo);
        }
        state.pathClock.duration=0;state.timelineActive=false;state.motion.value={{state.pos[0],state.pos[1],state.pos[2]}};state.motion.set({{target[0],target[1],target[2]}},milliseconds,curve);for(int i=0;i<3;++i)state.pos[i]=state.motion.value[i];return 0;
    } catch (const std::exception &error) { return sq_throwerror(vm, error.what()); }
}
static SQInteger camRotate(HSQUIRRELVM vm) {
    SQInteger top = sq_gettop(vm);
    if (top != 4 && top != 6) return sq_throwerror(vm, "Camera rotate expects angles and optional time and tempo");
    try {
        auto &state = camera(vm);
        double target[3]; camVec3(vm, 2, target);
        double milliseconds=0;int curve=0;
        if (top == 6) {
            auto time = camNumber(vm, 5);
            SQInteger tempo;
            if (time < 0 || time > 86400000 || sq_gettype(vm, 6) != OT_INTEGER || SQ_FAILED(sq_getinteger(vm, 6, &tempo)) || tempo < 0 || tempo > 60)
                return sq_throwerror(vm, "Invalid camera rotate time or tempo");
            milliseconds=time;curve=int(tempo);
        }
        state.rotation.value={{state.rot[0],state.rot[1],state.rot[2]}};state.rotation.set({{target[0],target[1],target[2]}},milliseconds,curve);for(int i=0;i<3;++i)state.rot[i]=state.rotation.value[i];return 0;
    } catch (const std::exception &error) { return sq_throwerror(vm, error.what()); }
}
static SQInteger camDelta(HSQUIRRELVM vm) {
    if (sq_gettop(vm) != 4) return sq_throwerror(vm, "Camera delta expects three numbers");
    try {
        auto &state = camera(vm);
        double delta[3]; camVec3(vm, 2, delta);
        state.pos[0] += delta[0]; state.pos[1] += delta[1]; state.pos[2] += delta[2];state.motion.value={{state.pos[0],state.pos[1],state.pos[2]}};state.motion.duration=state.motion.elapsed=0;return 0;
    } catch (const std::exception &error) { return sq_throwerror(vm, error.what()); }
}
static SQInteger camVecResults(HSQUIRRELVM vm, const double *values) {
    if (sq_gettop(vm) != 1) return sq_throwerror(vm, "Camera getter expects no arguments");
    try { camResults(vm, values[0], values[1], values[2]); return 0; }
    catch (const std::exception &error) { return sq_throwerror(vm, error.what()); }
}
static SQInteger camGetMove(HSQUIRRELVM vm) { return camVecResults(vm, camera(vm).pos); }
static SQInteger camGetRotate(HSQUIRRELVM vm) { return camVecResults(vm, camera(vm).rot); }
static SQInteger camGetPosition(HSQUIRRELVM vm) { return camVecResults(vm, camera(vm).pos); }
static SQInteger camGetLookAt(HSQUIRRELVM vm) { return camVecResults(vm, camera(vm).look); }
static SQInteger camGetFov(HSQUIRRELVM vm) {
    if (sq_gettop(vm) != 1) return sq_throwerror(vm, "Camera fov expects no arguments");
    try { sq_pushfloat(vm, camera(vm).fov); return 1; }
    catch (const std::exception &error) { return sq_throwerror(vm, error.what()); }
}
static SQInteger camFixedLook(HSQUIRRELVM vm) {
    if (sq_gettop(vm) != 1) return sq_throwerror(vm, "Camera fixed-look flag expects no arguments");
    try { sq_pushbool(vm, camera(vm).fixedLook ? SQTrue : SQFalse); return 1; }
    catch (const std::exception &error) { return sq_throwerror(vm, error.what()); }
}
static SQInteger camSetFixedLook(HSQUIRRELVM vm) {
    SQInteger value;
    if (sq_gettop(vm) != 2 || SQ_FAILED(sq_getinteger(vm, 2, &value)) || (value != 0 && value != 1))
        return sq_throwerror(vm, "Camera fixed-look flag expects 0 or 1");
    try { camera(vm).fixedLook = (value == 1); return 0; }
    catch (const std::exception &error) { return sq_throwerror(vm, error.what()); }
}
static SQInteger camScreenSize(HSQUIRRELVM vm) {
    if (sq_gettop(vm) != 2) return sq_throwerror(vm, "Camera screen size expects one depth");
    try {
        double depth=std::abs(camNumber(vm,2));
        auto &context = *static_cast<Context *>(sq_getforeignptr(vm));
        auto &c=camera(vm);double h=c.ortho?c.orthoHeight:2*depth*std::tan(c.fov*M_PI/360);double w=c.ortho?c.orthoWidth:h*(c.aspect>0?c.aspect:double(context.width)/context.height);camResults(vm,w,h,0);
        return 0;
    } catch (const std::exception &error) { return sq_throwerror(vm, error.what()); }
}
static SQInteger camSetTimeScale(HSQUIRRELVM vm){try {if(sq_gettop(vm)!=2)throw std::runtime_error("Camera timescale expects one number");auto scale=camNumber(vm,2);if(scale<0||scale>1000)throw std::runtime_error("Invalid camera timescale");camera(vm).timeScale=scale;return 0;}catch(const std::exception &e){return sq_throwerror(vm,e.what());}}
static void tn_register_camera(HSQUIRRELVM vm) {
    sq_pushroottable(vm); sq_pushstring(vm, "SQCamera", -1); sq_newclass(vm, SQFalse); sq_settypetag(vm, -1, &cameraTag);
    struct Method { const char *name; SQFUNCTION fn; };
    const Method methods[] = {
        {"constructor", camConstruct}, {"create", camCreatePersp}, {"createOrtho", camCreateOrtho},
        {"lookAt", camLook}, {"setUp", camUp}, {"move3D", camTeleport}, {"rotate", camRotate}, {"moveDelta", camDelta},
        {"shake3D", camChecked<camAction>}, {"randomShake3D", camChecked<camAction>}, {"shake", camChecked<camAction>}, {"randomShake", camChecked<camAction>}, {"setTimeScale", camSetTimeScale},
        {"getMove", camGetMove}, {"getRotate", camGetRotate}, {"getPosition", camGetPosition}, {"getLookAt", camGetLookAt},
        {"getFov", camGetFov}, {"isMoving", camChecked<camAction>}, {"isRotating", camChecked<camAction>},
        {"setSceneCamera", camChecked<camAction>}, {"resetBezier", camChecked<camAction>}, {"setBezier3D", camChecked<camAction>}, {"beginBezier", camChecked<camAction>},
        {"getBezierTimer", camChecked<camAction>}, {"setBezierTimer", camChecked<camAction>}, {"resetTimeline", camChecked<camAction>}, {"setTimeline", camChecked<camAction>},
        {"beginTimeline", camChecked<camAction>}, {"getTimelineTimer", camChecked<camAction>}, {"setTimelineTimer", camChecked<camAction>},
        {"setFixedLookAt", camSetFixedLook}, {"isFixedLookAt", camFixedLook},
        {"calcScreenSize", camScreenSize}, {"serialize", tn_visual_serialize}, {"deserialize", tn_visual_deserialize},
        {"setMoveTimer", camChecked<camAction>}, {"setRotateTimer", camChecked<camAction>}, {"setShakeTimer", camChecked<camAction>},
        {"getMoveTimer", camChecked<camAction>}, {"getRotateTimer", camChecked<camAction>}, {"getShakeTimer", camChecked<camAction>},
    };
    for (auto method : methods) { sq_pushstring(vm, method.name, -1);if(method.fn==camChecked<camAction>){sq_pushstring(vm,method.name,-1);sq_newclosure(vm,method.fn,1);}else sq_newclosure(vm,method.fn,0);sq_setnativeclosurename(vm,-1,method.name);sq_newslot(vm, -3, SQFalse); }
    sq_newslot(vm, -3, SQFalse); sq_pop(vm, 1);
}
static SQInteger setClearTrue(HSQUIRRELVM vm) {
    SQInteger value;
    if(sq_gettop(vm)!=2||SQ_FAILED(sq_getinteger(vm,2,&value))||(value!=0&&value!=1))return sq_throwerror(vm,"SetClearTrue expects 0 or 1");
    // ponytail: the local save owns clear state; add store/achievement sync when a host service exists.
    return 0;
}
static SQInteger systemCall(HSQUIRRELVM vm) {
    const SQChar *command = nullptr;
    if (sq_gettop(vm) != 2 || SQ_FAILED(sq_getstring(vm, 2, &command)) || sq_getsize(vm, 2) > 2048 ||
        strlen(command) != (size_t)sq_getsize(vm, 2))
        return sq_throwerror(vm, "SystemCall expects a command of at most 2048 bytes without NUL");
    // The scripts pass web links and, on F1, the save folder to show. Other Windows shell commands have no macOS equivalent and report failure.
    auto &context = *static_cast<Context *>(sq_getforeignptr(vm));
    bool web = !strncmp(command, "http://", 7) || !strncmp(command, "https://", 8);
    for (const SQChar *c = command; web && *c; ++c) if ((unsigned char)*c <= 0x20 || *c == 0x7F) web = false;
    bool folder = !web && !context.saveRoot.empty() && context.saveRoot == command;
    if (web) context.openURL = command;
    if (folder) context.openURL = "file://" + context.saveRoot;
    sq_pushinteger(vm, web || folder ? 0 : -1); return 1;
}
// The story restarts the program at some points; the host tears the session down and boots a new one.
static SQInteger rebootRequest(HSQUIRRELVM vm) {
    if (sq_gettop(vm) != 1) return sq_throwerror(vm, "RebootRequest expects no arguments");
    static_cast<Context *>(sq_getforeignptr(vm))->rebootRequested = true; return 0;
}
// Vector and quaternion helpers. Mware passes operands through root-table slots (SQMATH_V3_1_X ...) and
// reads results from SQMATH_RET_n, like the getters on sprites and cameras.
static double mathIn(HSQUIRRELVM vm, const char *name) {
    SQFloat value = 0;
    sq_pushroottable(vm); sq_pushstring(vm, name, -1);
    bool ok = SQ_SUCCEEDED(sq_get(vm, -2)) && SQ_SUCCEEDED(sq_getfloat(vm, -1, &value)) && std::isfinite(value);
    sq_settop(vm, 1);
    if (!ok) throw std::runtime_error(std::string("Math operand is not a finite number: ") + name);
    return value;
}
static void mathOut(HSQUIRRELVM vm, std::initializer_list<double> values) {
    sq_pushroottable(vm); int index = 1;
    for (auto value : values) {
        auto name = "SQMATH_RET_" + std::to_string(index++);
        sq_pushstring(vm, name.c_str(), -1); sq_pushfloat(vm, (SQFloat)value); sq_newslot(vm, -3, SQFalse);
    }
    sq_pop(vm, 1);
}
struct V3 { double x, y, z; };
struct Quat { double x, y, z, w; };
static V3 mathV3(HSQUIRRELVM vm, int n) {
    std::string base = "SQMATH_V3_" + std::to_string(n) + "_";
    return {mathIn(vm, (base + "X").c_str()), mathIn(vm, (base + "Y").c_str()), mathIn(vm, (base + "Z").c_str())};
}
static Quat mathQ(HSQUIRRELVM vm, int n) {
    std::string base = "SQMATH_Q_" + std::to_string(n) + "_";
    return {mathIn(vm, (base + "X").c_str()), mathIn(vm, (base + "Y").c_str()), mathIn(vm, (base + "Z").c_str()), mathIn(vm, (base + "W").c_str())};
}
static Quat quatMul(const Quat &a, const Quat &b) {
    return {a.w*b.x + a.x*b.w + a.y*b.z - a.z*b.y, a.w*b.y - a.x*b.z + a.y*b.w + a.z*b.x,
            a.w*b.z + a.x*b.y - a.y*b.x + a.z*b.w, a.w*b.w - a.x*b.x - a.y*b.y - a.z*b.z};
}
static Quat quatAxis(V3 axis, double degrees) {
    double length = std::sqrt(axis.x*axis.x + axis.y*axis.y + axis.z*axis.z), half = degrees * M_PI / 360;
    if (length == 0) return {0, 0, 0, 1};
    double s = std::sin(half) / length;
    return {axis.x*s, axis.y*s, axis.z*s, std::cos(half)};
}
static V3 quatRotate(const Quat &q, V3 v) {
    Quat p {v.x, v.y, v.z, 0}, c {-q.x, -q.y, -q.z, q.w}, r = quatMul(quatMul(q, p), c);
    return {r.x, r.y, r.z};
}
// ponytail: angles are taken as degrees and Euler turns apply roll (z), then pitch (x), then yaw (y), the Direct3D order.
// The scripts only reach these through 3D camera moves; confirm against an engine capture if a scene looks wrong.
static Quat quatEuler(V3 degrees) {
    return quatMul(quatAxis({0, 1, 0}, degrees.y), quatMul(quatAxis({1, 0, 0}, degrees.x), quatAxis({0, 0, 1}, degrees.z)));
}
template<int op> static SQInteger mathOp(HSQUIRRELVM vm) {
    try {
        if (sq_gettop(vm) != 1) throw std::runtime_error("SQMATH helpers take their operands from the root table");
        if (op < 12) {
            V3 a = mathV3(vm, 1);
            if (op == 0) { V3 b = mathV3(vm, 2); mathOut(vm, {a.x + b.x, a.y + b.y, a.z + b.z}); }
            else if (op == 1) { V3 b = mathV3(vm, 2); mathOut(vm, {a.x - b.x, a.y - b.y, a.z - b.z}); }
            else if (op == 2) { V3 b = mathV3(vm, 2); mathOut(vm, {a.x*b.x + a.y*b.y + a.z*b.z}); }
            else if (op == 3) { V3 b = mathV3(vm, 2); mathOut(vm, {a.y*b.z - a.z*b.y, a.z*b.x - a.x*b.z, a.x*b.y - a.y*b.x}); }
            else if (op == 4) { double s = mathIn(vm, "SQMATH_V3_2_X"); mathOut(vm, {a.x*s, a.y*s, a.z*s}); }
            else if (op == 5) { double s = mathIn(vm, "SQMATH_V3_2_X"); if (s == 0) throw std::runtime_error("Vector division by zero"); mathOut(vm, {a.x/s, a.y/s, a.z/s}); }
            else if (op == 6) { double l = std::sqrt(a.x*a.x + a.y*a.y + a.z*a.z); if (l == 0) mathOut(vm, {0, 0, 0}); else mathOut(vm, {a.x/l, a.y/l, a.z/l}); }
            else if (op == 7) mathOut(vm, {a.x*a.x + a.y*a.y + a.z*a.z});
            else if (op == 8) mathOut(vm, {std::sqrt(a.x*a.x + a.y*a.y + a.z*a.z)});
            else if (op == 9) { V3 r = quatRotate(quatEuler(mathV3(vm, 2)), a); mathOut(vm, {r.x, r.y, r.z}); }
            else if (op == 10) { V3 r = quatRotate(quatAxis(mathV3(vm, 2), mathIn(vm, "SQMATH_Q_1_X")), a); mathOut(vm, {r.x, r.y, r.z}); }
            else { V3 r = quatRotate(mathQ(vm, 1), a); mathOut(vm, {r.x, r.y, r.z}); }
        } else if (op == 20) { Quat q = quatEuler(mathV3(vm, 1)); mathOut(vm, {q.x, q.y, q.z, q.w}); }
        else if (op == 21) { Quat q = quatAxis(mathV3(vm, 1), mathIn(vm, "SQMATH_V3_2_X")); mathOut(vm, {q.x, q.y, q.z, q.w}); }
        else {
            Quat a = mathQ(vm, 1);
            double lengthSq = a.x*a.x + a.y*a.y + a.z*a.z + a.w*a.w;
            if (op == 12) { Quat b = mathQ(vm, 2); mathOut(vm, {a.x + b.x, a.y + b.y, a.z + b.z, a.w + b.w}); }
            else if (op == 13) { Quat b = mathQ(vm, 2); mathOut(vm, {a.x - b.x, a.y - b.y, a.z - b.z, a.w - b.w}); }
            else if (op == 14) { Quat r = quatMul(a, mathQ(vm, 2)); mathOut(vm, {r.x, r.y, r.z, r.w}); }
            else if (op == 15) { Quat b = mathQ(vm, 2); mathOut(vm, {a.x*b.x + a.y*b.y + a.z*b.z + a.w*b.w}); }
            else if (op == 16) { double l = std::sqrt(lengthSq); if (l == 0) mathOut(vm, {0, 0, 0, 1}); else mathOut(vm, {a.x/l, a.y/l, a.z/l, a.w/l}); }
            else if (op == 17) mathOut(vm, {lengthSq});
            else if (op == 18) mathOut(vm, {std::sqrt(lengthSq)});
            else mathOut(vm, {-a.x, -a.y, -a.z, a.w});
        }
        return 0;
    } catch (const std::exception &error) { return sq_throwerror(vm, error.what()); }
}
static void registerMath(HSQUIRRELVM vm) {
    struct Entry { const char *name; SQFUNCTION function; };
    const Entry entries[] = {
        {"SQMATH_V3_Add", mathOp<0>}, {"SQMATH_V3_Sub", mathOp<1>}, {"SQMATH_V3_Dot", mathOp<2>}, {"SQMATH_V3_Cross", mathOp<3>},
        {"SQMATH_V3_MulS", mathOp<4>}, {"SQMATH_V3_DivS", mathOp<5>}, {"SQMATH_V3_Norm", mathOp<6>}, {"SQMATH_V3_LenSq", mathOp<7>},
        {"SQMATH_V3_Len", mathOp<8>}, {"SQMATH_V3_RotZXY", mathOp<9>}, {"SQMATH_V3_RotAxis", mathOp<10>}, {"SQMATH_V3_RotQ", mathOp<11>},
        {"SQMATH_Q_Add", mathOp<12>}, {"SQMATH_Q_Sub", mathOp<13>}, {"SQMATH_Q_Mul", mathOp<14>}, {"SQMATH_Q_Dot", mathOp<15>},
        {"SQMATH_Q_Norm", mathOp<16>}, {"SQMATH_Q_LenSq", mathOp<17>}, {"SQMATH_Q_Len", mathOp<18>}, {"SQMATH_Q_Conj", mathOp<19>},
        {"SQMATH_Q_RotXYZ", mathOp<20>}, {"SQMATH_Q_RotAxis", mathOp<21>}};
    sq_pushroottable(vm);
    for (auto entry : entries) { sq_pushstring(vm, entry.name, -1); sq_newclosure(vm, entry.function, 0); sq_newslot(vm, -3, SQFalse); }
    // The wrappers assign the operand slots with plain sets, so they must exist beforehand.
    for (const char *slot : {"SQMATH_V3_1_X", "SQMATH_V3_1_Y", "SQMATH_V3_1_Z", "SQMATH_V3_2_X", "SQMATH_V3_2_Y", "SQMATH_V3_2_Z",
                             "SQMATH_Q_1_X", "SQMATH_Q_1_Y", "SQMATH_Q_1_Z", "SQMATH_Q_1_W", "SQMATH_Q_2_X", "SQMATH_Q_2_Y", "SQMATH_Q_2_Z", "SQMATH_Q_2_W"}) {
        sq_pushstring(vm, slot, -1); sq_pushfloat(vm, 0); sq_newslot(vm, -3, SQFalse);
    }
    sq_pop(vm, 1);
}
struct TNSession {
    HSQUIRRELVM vm;
    Context context;
    bool started = false;
    bool finished = false;
    bool failed = false;
};
static void sessionError(TNSession *session, char *error, size_t capacity) {
    auto &message = session->context.message;
    if (message.empty()) {
        sq_getlasterror(session->vm); const SQChar *detail = nullptr;
        if (SQ_SUCCEEDED(sq_getstring(session->vm, -1, &detail))) message = detail;
        else message = "Squirrel load or execution failed";
        sq_pop(session->vm, 1);
    }
    if (capacity) { strncpy(error, message.c_str(), capacity - 1); error[capacity - 1] = 0; }
}
void tn_session_close(TNSession *session) {
    // Pending encoded writes released during teardown are discarded, not committed.
    if (session) { session->context.closing = true; sq_close(session->vm); delete session; }
}
TNSession *tn_session_open(const uint8_t *data, size_t size, int width, int height, TNLoadScript loader, void *user, char *error, size_t capacity) {
    auto *session = new TNSession;
    session->vm = sq_open(1024);
    session->context = Context {{}, loader, user, {}, width, height};
    session->context.sceneEffectsEnabled=true;session->context.sceneEffectTimeScale=1;
    HSQUIRRELVM vm = session->vm;
    sq_setforeignptr(vm, &session->context);
    sq_setcompilererrorhandler(vm, compileError);
    sq_newclosure(vm, reportError, 0); sq_seterrorhandler(vm);
    sq_pushroottable(vm); sqstd_register_mathlib(vm); sq_pop(vm, 1);
    registerApp(vm);
    registerMath(vm);
    tn_register_file(vm);
    tn_register_sound(vm);
    tn_register_sprite(vm);
    tn_register_camera(vm);
    tn_register_render_target(vm);
    tn_register_mask(vm);
    tn_register_text(vm);
    sq_pushroottable(vm); sq_pushstring(vm, "GetSavePathRoot", -1); sq_newclosure(vm, getSavePathRoot, 0); sq_newslot(vm, -3, SQFalse); sq_pop(vm, 1);
    if (loader) {
        sq_pushroottable(vm); sq_pushstring(vm, "Import", -1); sq_newclosure(vm, importScript, 0); sq_newslot(vm, -3, SQFalse);
        sq_pushstring(vm, "IncludeFile", -1); sq_newclosure(vm, importScript, 0); sq_newslot(vm, -3, SQFalse);
        sq_pushstring(vm, "GetScreenWidth", -1); sq_newclosure(vm, screenWidth, 0); sq_newslot(vm, -3, SQFalse);
        sq_pushstring(vm, "GetScreenHeight", -1); sq_newclosure(vm, screenHeight, 0); sq_newslot(vm, -3, SQFalse); sq_pop(vm, 1);
    }
    sq_pushroottable(vm); sq_pushstring(vm, "RandomI", -1); sq_newclosure(vm, randomInteger, 0); sq_newslot(vm, -3, SQFalse);
    sq_pushstring(vm, "print", -1); sq_newclosure(vm, printValue, 0); sq_newslot(vm, -3, SQFalse);
    sq_pushstring(vm, "SystemCall", -1); sq_newclosure(vm, systemCall, 0); sq_newslot(vm, -3, SQFalse);
    sq_pushstring(vm, "RebootRequest", -1); sq_newclosure(vm, rebootRequest, 0); sq_newslot(vm, -3, SQFalse);
    sq_pushstring(vm, "format", -1); sq_newclosure(vm, formatString, 0); sq_newslot(vm, -3, SQFalse);
    sq_pushstring(vm, "time", -1); sq_newclosure(vm, systemTime, 0); sq_newslot(vm, -3, SQFalse);
    sq_pushstring(vm, "date", -1); sq_newclosure(vm, systemDate, 0); sq_newslot(vm, -3, SQFalse);
    sq_pushstring(vm, "CreateReferenceTable", -1); sq_newclosure(vm, createReferenceTable, 0); sq_newslot(vm, -3, SQFalse);
    sq_pushstring(vm, "ClearReferenceTable", -1); sq_newclosure(vm, clearReferenceTable, 0); sq_newslot(vm, -3, SQFalse);
    sq_pushstring(vm, "SerializeRootTable", -1); sq_newclosure(vm, serializeRootTable, 0); sq_newslot(vm, -3, SQFalse);
    sq_pushstring(vm, "DeserializeRootTable", -1); sq_newclosure(vm, deserializeRootTable, 0); sq_newslot(vm, -3, SQFalse);
    sq_pop(vm, 1);
    sq_pushroottable(vm); sq_pushstring(vm, "CountTextLength", -1); sq_newclosure(vm, countTextLength, 0); sq_newslot(vm, -3, SQFalse); sq_pop(vm, 1);
    sq_pushroottable(vm); sq_pushstring(vm, "SetClearTrue", -1); sq_newclosure(vm, setClearTrue, 0); sq_newslot(vm, -3, SQFalse); sq_pop(vm, 1);
    Input input {data, size, 0};
    SQRESULT result = tn_register_scene(vm);
    if (SQ_SUCCEEDED(result)) result = loadScriptPayload(vm, input, true);
    if (SQ_FAILED(result)) { sessionError(session, error, capacity); tn_session_close(session); return nullptr; }
    return session;
}
std::vector<uint8_t> tn_read_save_url(HSQUIRRELVM vm, const char *url);
std::vector<uint8_t> tn_load_resource(HSQUIRRELVM vm, const char *path) {
    if (path && strncmp(path, "file://", 7) == 0) return tn_read_save_url(vm, path);
    auto &context = *static_cast<Context *>(sq_getforeignptr(vm));
    if (!context.resourceLoader) throw std::runtime_error("Resource loader is not configured");
    char error[4096] = {}; size_t size = 0;
    auto *bytes = context.resourceLoader(context.user, path, &size, error, sizeof(error));
    if (!bytes) throw std::runtime_error(error);
    std::vector<uint8_t> result(bytes, bytes + size); free(bytes); return result;
}
static CTFontRef configuredFont(HSQUIRRELVM vm, const char *face, double size) {
    const auto &files = static_cast<Context *>(sq_getforeignptr(vm))->fontFiles;
    auto found = files.find(face); if (found == files.end()) return nullptr;
    auto bytes = tn_load_resource(vm, found->second.c_str());
    CFDataRef data = CFDataCreate(nullptr, bytes.data(), bytes.size());
    CFArrayRef descriptors = CTFontManagerCreateFontDescriptorsFromData(data); CFRelease(data);
    if (!descriptors || CFArrayGetCount(descriptors) != 1) {
        if (descriptors) CFRelease(descriptors);
        throw std::runtime_error("Configured font must contain one valid font face");
    }
    CTFontRef font = CTFontCreateWithFontDescriptor((CTFontDescriptorRef)CFArrayGetValueAtIndex(descriptors, 0), size, nullptr);
    CFRelease(descriptors); return font;
}
void tn_session_add_font(TNSession *session, const char *face, const char *path) { session->context.fontFiles[face] = path; }
void tn_session_set_resource_loader(TNSession *session, TNLoadScript loader) { session->context.resourceLoader = loader; }
void tn_session_frame_time(TNSession *session, double seconds) {
    session->context.frameSpeed=seconds*60;
}
void tn_advance_volumes(HSQUIRRELVM vm, double seconds) {
    auto &context = *static_cast<Context *>(sq_getforeignptr(vm));
    double ms = seconds * 1000;
    advanceVolumeFades(context.groupFades, ms, [&](const std::string &name, double value) { tn_update_sound_group(vm, name.c_str(), value); });
    advanceVolumeFades(context.typeFades, ms, [&](int type, double value) { tn_update_sound_type(vm, type, value); });
}
int tn_session_request_close(TNSession *session, char *error, size_t capacity) {
    if(session->failed || session->finished) return 0;
    auto vm=session->vm; auto top=sq_gettop(vm);
    sq_pushroottable(vm); sq_pushstring(vm,"_tnCloseCallback",-1);
    if(SQ_FAILED(sq_get(vm,-2))) {sq_settop(vm,top);return 0;}
    auto thread=sq_newthread(vm,128); sq_move(thread,vm,-2); sq_pushroottable(thread);
    session->context.message.clear();
    auto result=sq_call(thread,1,SQFalse,SQTrue);
    if(SQ_FAILED(result)||sq_getvmstate(thread)==SQ_VMSTATE_SUSPENDED) {
        if(session->context.message.empty())session->context.message="Close callback failed or suspended";
        sessionError(session,error,capacity);session->failed=true;sq_settop(vm,top);return 2;
    }
    sq_settop(vm,top);return 1;
}
int tn_session_sprite_count(TNSession *session) { return session->context.sprites.size(); }
void tn_session_key(TNSession *session, int key, int down) {
    if(key<0||key>255) return;
    auto &state=session->context.keys[key];
    if(down) {if(state==0||state==3) {state=1; session->context.keyDownAt[key]=std::chrono::steady_clock::now();}} else {if(state==1)state=4;else if(state==2)state=3;}
}
void tn_session_wheel(TNSession *session, int notches) {
    auto &pending=session->context.wheelPending;
    pending=std::max(-8,std::min(8,pending+notches));
}
void tn_session_mouse(TNSession *session, double x, double y) {
    if (!std::isfinite(x) || !std::isfinite(y)) return;
    session->context.mouseX = x; session->context.mouseY = y;
}
CGImageRef tn_session_render(TNSession *session,int width,int height,char *error,size_t capacity){
    CGImageRef sprites=nullptr,textImage=nullptr;
    try {sprites=tn_render_sprites(session->vm,width,height);textImage=tn_render_texts(session->vm,sprites,width,height);auto image=tn_apply_scene_effects(session->vm,textImage);CGImageRelease(textImage);CGImageRelease(sprites);return image;}
    catch(const std::exception &e){if(sprites)CGImageRelease(sprites);if(textImage)CGImageRelease(textImage);if(capacity){strncpy(error,e.what(),capacity-1);error[capacity-1]=0;}return nullptr;}
}

const char *tn_session_window_title(TNSession *session) { return session->context.windowTitle.c_str(); }
const char *tn_session_save_error(TNSession *session) { return session->context.saveError.c_str(); }
unsigned tn_session_display_config(TNSession *session, int *fullScreen, int *fixedAspect, int *width, int *height) {
    const auto &context = session->context;
    *fullScreen = context.displayFullScreen; *width = context.displayWidth; *height = context.displayHeight;
    // Mware keeps the aspect ratio until a script or stored setting says otherwise.
    *fixedAspect = (context.displaySeeded || context.displayRevision) ? context.displayFixedAspect : 1;
    return context.displayRevision;
}
void tn_session_set_display_config(TNSession *session, int fullScreen, int fixedAspect, int width, int height) {
    auto &context = session->context;
    context.displayFullScreen = fullScreen != 0; context.displayFixedAspect = fixedAspect != 0;
    context.displayWidth = width > 0 && height > 0 ? width : 0; context.displayHeight = width > 0 && height > 0 ? height : 0;
    context.displaySeeded = true;
    for (void *pointer : context.apps) {
        auto &config = static_cast<AppState *>(pointer)->config;
        config.fullScreen = context.displayFullScreen; config.fixedAspect = context.displayFixedAspect;
        config.screenW = context.displayWidth; config.screenH = context.displayHeight;
    }
}
int tn_session_exit_requested(TNSession *session) { return session->context.exitRequested ? 1 : 0; }
int tn_session_reboot_requested(TNSession *session) { return session->context.rebootRequested ? 1 : 0; }
int tn_session_take_cursor_warp(TNSession *session, double *x, double *y) {
    if (!session->context.cursorWarp) return 0;
    session->context.cursorWarp = false; *x = session->context.cursorWarpX; *y = session->context.cursorWarpY; return 1;
}
const char *tn_session_take_open_url(TNSession *session) {
    session->context.takenURL.swap(session->context.openURL); session->context.openURL.clear();
    return session->context.takenURL.c_str();
}
const char *tn_session_dump(TNSession *session) {
    auto &dump = session->context.dump;
    dump.clear();
    char head[128];
    snprintf(head, sizeof(head), "sprites=%zu texts=%zu\n", session->context.sprites.size(), session->context.texts.size());
    dump += head;
    tn_describe_sprites(session->vm, dump);
    tn_describe_texts(session->vm, dump);
    tn_describe_sounds(session->vm, dump);
    dump += "stack:\n";
    SQStackInfos info;
    char frame[256];
    for (SQInteger level = 1; level <= 12; ++level) {
        if (SQ_FAILED(sq_stackinfos(session->vm, level, &info))) break;
        snprintf(frame, sizeof(frame), " #%d %s:%d %s\n", (int)level, info.source ? info.source : "?",
            (int)info.line, info.funcname ? info.funcname : "?");
        dump += frame;
    }
    return dump.c_str();
}
void tn_session_set_movie_root(TNSession *session, const char *path) { session->context.movieRoot = path; }
void tn_session_set_save_root(TNSession *session, const char *path) {
    session->context.saveRoot = path;
}
int tn_session_step(TNSession *session, char *error, size_t capacity) {
    if (session->failed) { sessionError(session, error, capacity); return 1; }
    if (session->finished) return 0;
    // A modal message box nests the runloop on the timer thread; steps re-entered meanwhile stay suspended.
    if (session->context.modalDepth > 0) return 2;
    HSQUIRRELVM vm = session->vm;
    session->context.message.clear();
    { auto &c=session->context; c.wheel=c.wheelPending>0?1:c.wheelPending<0?-1:0; c.wheelPending-=c.wheel; }
    tn_gamepad_update();
    tn_advance_sprites(vm,session->context.frameSpeed/60);
    tn_advance_sounds(vm,session->context.frameSpeed/60);
    tn_advance_texts(vm,session->context.frameSpeed/60);
    tn_advance_cameras(vm,session->context.frameSpeed/60);
    tn_advance_volumes(vm,session->context.frameSpeed/60);
    SQRESULT result;
    if (!session->started) {
        session->started = true;
        sq_pushroottable(vm); result = sq_call(vm, 1, SQFalse, SQTrue);
    } else { result = sq_wakeupvm(vm, SQFalse, SQFalse, SQTrue, SQFalse); }
    for(auto &key:session->context.keys) { if(key==1)key=2; else if(key==3)key=0; else if(key==4)key=3; }
    if (SQ_FAILED(result)) { session->failed = true; sessionError(session, error, capacity); return 1; }
    if (session->context.exitRequested || session->context.rebootRequested) { session->finished = true; return 0; }
    if (sq_getvmstate(vm) == SQ_VMSTATE_SUSPENDED) return 2;
    session->finished = true;
    return 0;
}
int tn_session_eval_probe(TNSession *session, const char *source, char *error, size_t capacity) {
    auto vm = session->vm; auto top = sq_gettop(vm);
    auto thread = sq_newthread(vm, 128);
    auto result = sq_compilebuffer(thread, source, strlen(source), "snapshot-probe", SQTrue);
    if (SQ_SUCCEEDED(result)) { sq_pushroottable(thread); result = sq_call(thread, 1, SQFalse, SQTrue); }
    if (SQ_FAILED(result)) {
        sq_getlasterror(thread); const SQChar *detail = nullptr;
        if (SQ_SUCCEEDED(sq_getstring(thread, -1, &detail)) && capacity) { strncpy(error, detail, capacity - 1); error[capacity - 1] = 0; }
        sq_pop(thread, 1);
    }
    sq_settop(vm, top);
    return SQ_SUCCEEDED(result) ? 0 : 1;
}
int tn_squirrel(const uint8_t *data, size_t size, int execute, int width, int height, TNLoadScript loader, void *user, char *error, size_t capacity) {
    TNSession *session = tn_session_open(data, size, width, height, loader, user, error, capacity);
    if (!session) return 1;
    int result = execute ? tn_session_step(session, error, capacity) : 0;
    if (result == 2) {
        session->context.message = "Script suspended; use a persistent ScriptSession to resume";
        sessionError(session, error, capacity); result = 1;
    }
    tn_session_close(session);
    return result;
}

void tn_advance_cameras(HSQUIRRELVM vm,double seconds) {
    auto &context=*static_cast<Context *>(sq_getforeignptr(vm));context.sceneEffects.advance(seconds*1000*context.sceneEffectTimeScale);
    for(auto p:context.cameras){auto &c=*static_cast<CameraState *>(p);double ms=seconds*1000*c.timeScale;c.motion.advance(ms);c.rotation.advance(ms);c.pathClock.advance(ms);c.shakePower.advance(ms);
        for(int i=0;i<3;++i){c.pos[i]=c.motion.value[i];c.rot[i]=c.rotation.value[i];}
        if(!c.timelineActive&&!c.path.empty()&&c.pathClock.duration>0){auto points=c.path;double t=c.pathClock.value[0];for(size_t n=points.size();n>1;--n)for(size_t j=0;j<n-1;++j)for(int i=0;i<3;++i)points[j][i]+=(points[j+1][i]-points[j][i])*t;for(int i=0;i<3;++i)c.pos[i]=points[0][i];}
        if(c.timelineActive&&!c.timeline.empty()){
            double total=0;for(auto &frame:c.timeline)total+=frame.time;double at=c.pathClock.value[0]*total;
            auto previous=c.timeline.front();for(auto &frame:c.timeline){if(at<=frame.time){double t=frame.time>0?at/frame.time:1;double curved=t*t*(3-2*t);t+=(curved-t)*frame.curve;for(int i=0;i<3;++i){c.pos[i]=previous.pos[i]+(frame.pos[i]-previous.pos[i])*t;c.rot[i]=previous.rot[i]+(frame.rot[i]-previous.rot[i])*t;}c.fov=previous.fov+(frame.fov-previous.fov)*t;break;}at-=frame.time;previous=frame;}
        }

    }
}
bool tn_camera_project(HSQUIRRELVM vm,const std::string &name,double x,double y,double z,TNVertex &vertex,double depth,double referenceFov) {
    auto &context=*static_cast<Context *>(sq_getforeignptr(vm));CameraState *camera=nullptr;
    for(auto p:context.cameras){auto c=static_cast<CameraState *>(p);if(c->name==name){camera=c;break;}}
    if(!camera)return false;auto &c=*camera;
    // Mware sprite coordinates are pixels on a plane centred on the screen; camera coordinates are left-handed.
    V3 world{x-context.width/2.0,context.height/2.0-y,z+depth},eye{c.pos[0],c.pos[1],c.pos[2]},target{c.look[0],c.look[1],c.look[2]},up{c.up[0],c.up[1],c.up[2]};
    if(c.shakePower.active()){auto q=c.shakePower.value;eye.x+=tn_shake_axis(c.shakePower.elapsed,c.shakePeriod,q[0],c.randomShake,c.shakeInterpolation,c.shakeBeatTempo,0,17);eye.y+=tn_shake_axis(c.shakePower.elapsed,c.shakePeriod,q[1],c.randomShake,c.shakeInterpolation,c.shakeBeatTempo,1,17);eye.z+=tn_shake_axis(c.shakePower.elapsed,c.shakePeriod,q[2],c.randomShake,c.shakeInterpolation,c.shakeBeatTempo,2,17);}
    auto subtract=[](V3 a,V3 b){return V3{a.x-b.x,a.y-b.y,a.z-b.z};};auto dot=[](V3 a,V3 b){return a.x*b.x+a.y*b.y+a.z*b.z;};auto cross=[](V3 a,V3 b){return V3{a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};};
    auto norm=[&](V3 a){double n=std::sqrt(dot(a,a));return n>1e-8?V3{a.x/n,a.y/n,a.z/n}:V3{0,0,1};};
    V3 forward=c.fixedLook?norm(subtract(target,eye)):V3{0,0,1};auto q=quatEuler({c.rot[0],c.rot[1],c.rot[2]});forward=quatRotate(q,forward);up=quatRotate(q,up);
    auto right=norm(cross(up,forward));up=norm(cross(forward,right));auto delta=subtract(world,eye);double vx=dot(delta,right),vy=dot(delta,up),vz=dot(delta,forward);

    double aspect=c.aspect>0?c.aspect:double(context.width)/context.height;
    if(c.ortho){vertex.x=context.width*(.5+vx/c.orthoWidth);vertex.y=context.height*(.5-vy/c.orthoHeight);vertex.w=1;vertex.clip=vz/c.nearClip;return true;}
    double fov=c.fov;if(referenceFov>0&&referenceFov<180)fov=referenceFov;double scale=context.height/(2*std::tan(fov*M_PI/360));
    double w=vz/c.nearClip;vertex.x=context.width/2.0*w+vx*scale/c.nearClip*(double(context.width)/context.height/aspect);vertex.y=context.height/2.0*w-vy*scale/c.nearClip;vertex.w=w;vertex.clip=w;return true;
}
void tn_set_scene_effect(HSQUIRRELVM vm,double x,double y,double start,double end,double ms,int tempo) {
    auto &fx=static_cast<Context *>(sq_getforeignptr(vm))->sceneEffects;fx.radialCenter={{x,y}};auto &t=fx.tracks[TNEffects::radial];t.value={{start,0,0}};t.set({{end,0,0}},ms,tempo);
}
CGImageRef tn_apply_scene_effects(HSQUIRRELVM vm,CGImageRef image) {auto &context=*static_cast<Context *>(sq_getforeignptr(vm));return context.sceneEffectsEnabled?tn_effect_image(image,context.sceneEffects):CGImageRetain(image);}

bool tn_camera_visual_state(HSQUIRRELVM vm,SQInteger index,TNVisualState &a){
    SQUserPointer p=nullptr;if(SQ_FAILED(sq_getinstanceup(vm,index,&p,&cameraTag))||!p)return false;auto &c=*static_cast<CameraState *>(p);a.native();
    a.fields(c.name,c.pos,c.look,c.up,c.rot,c.fov,c.aspect,c.nearClip,c.farClip,c.orthoWidth,c.orthoHeight,c.timeScale,c.fixedLook,c.ortho,c.scene,c.motion,c.rotation,c.path,c.pathClock,c.shakePower,c.shakePeriod,c.randomShake,c.timelineActive);
    if(a.revision>=2)a.fields(c.shakeInterpolation,c.shakeBeatTempo);
    uint32_t n=uint32_t(c.timeline.size());a.field(n);if(n>1024)throw std::runtime_error("Camera timeline state limit exceeded");if(a.loading)c.timeline.resize(n);for(auto &f:c.timeline)a.fields(f.pos,f.rot,f.fov,f.time,f.curve);
    if(c.fov<=0||c.fov>=180||c.nearClip<=0||c.farClip<=c.nearClip||c.orthoWidth<=0||c.orthoHeight<=0||c.timeScale<0)throw std::runtime_error("Invalid camera visual state");return true;
}
void tn_scene_visual_state(HSQUIRRELVM vm,TNVisualState &a){a.native();auto &context=*static_cast<Context *>(sq_getforeignptr(vm));a.fields(context.sceneEffects,context.sceneEffectsEnabled,context.sceneEffectTimeScale);}

SQInteger tn_scene_effect_method(HSQUIRRELVM vm){
    try {const char *operation=nullptr;if(SQ_FAILED(sq_getstring(vm,2,&operation)))throw std::runtime_error("Invalid scene effect operation");auto &context=*static_cast<Context *>(sq_getforeignptr(vm));auto &track=context.sceneEffects.tracks[TNEffects::radial];std::string op(operation);
        if(op=="get"&&sq_gettop(vm)==2){sq_pushinteger(vm,SQInteger(track.elapsed));return 1;}
        if(op=="set"&&sq_gettop(vm)==7){auto x=camNumber(vm,3),y=camNumber(vm,4),power=camNumber(vm,5),ms=camNumber(vm,6),tempo=sq_gettype(vm,7)==OT_NULL?0:camNumber(vm,7);if(ms<0||ms>86400000||tempo<0||tempo>60||tempo!=floor(tempo))throw std::runtime_error("Invalid scene effect timing");context.sceneEffects.radialCenter={{x,y}};track.set({{power,0,0}},ms,int(tempo));return 0;}
        if(sq_gettop(vm)==3){auto n=camNumber(vm,3);if(op=="timer"&&n>=0&&n<=86400000){track.seek(n);return 0;}if(op=="scale"&&n>=0){context.sceneEffectTimeScale=n;return 0;}if(op=="enable"&&(n==0||n==1)){context.sceneEffectsEnabled=n!=0;return 0;}}
        throw std::runtime_error("Invalid scene effect arguments");
    }catch(const std::exception &e){return sq_throwerror(vm,e.what());}
}

double tn_camera_far(HSQUIRRELVM vm,const std::string &name){auto &context=*static_cast<Context *>(sq_getforeignptr(vm));for(auto p:context.cameras){auto &c=*static_cast<CameraState *>(p);if(c.name==name)return c.farClip/c.nearClip;}return 1e30;}

bool &tn_visual_file_callbacks(HSQUIRRELVM vm){return static_cast<Context *>(sq_getforeignptr(vm))->visualFileCallbacks;}

std::string tn_scene_camera(HSQUIRRELVM vm){for(auto p:static_cast<Context *>(sq_getforeignptr(vm))->cameras){auto &c=*static_cast<CameraState *>(p);if(c.scene)return c.name;}return {}; }
