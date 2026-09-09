#include "TotonoNative.h"
#include <CommonCrypto/CommonCryptor.h>
#include <CommonCrypto/CommonDigest.h>
#include <zstd.h>
#include <squirrel.h>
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

SQRESULT tn_register_scene(HSQUIRRELVM vm);

static char appTag;
struct AppState {
    std::chrono::steady_clock::time_point started = std::chrono::steady_clock::now();
    std::map<std::string, CTFontRef> fonts;
    std::set<std::string> soundGroups;
    ~AppState() { for (const auto &entry : fonts) CFRelease(entry.second); }
};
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
    if (strlen(face) != (size_t)sq_getsize(vm, 3) || strcmp(face, "ＭＳ Ｐゴシック") || weight != 400 || charset != 10 || vertical != 0 || noAA != 0)
        return sq_throwerror(vm, "Unsupported SQApp.loadSystemFont profile; only startup horizontal MS PGothic regular is implemented");
    auto *app = static_cast<AppState *>(pointer);
    if (app->fonts.size() >= 128 && !app->fonts.count(alias)) return sq_throwerror(vm, "System font limit reached");
    // ponytail: explicit macOS substitute for the Windows startup face; exact metrics need the original font.
    CTFontRef font = CTFontCreateWithName(CFSTR("HiraginoSans-W3"), size, nullptr);
    if (!font) return sq_throwerror(vm, "Core Text could not create the startup font");
    CFStringRef resolved = CTFontCopyPostScriptName(font);
    bool matches = resolved && CFEqual(resolved, CFSTR("HiraginoSans-W3"));
    if (resolved) CFRelease(resolved);
    if (!matches) { CFRelease(font); return sq_throwerror(vm, "Startup substitute HiraginoSans-W3 is unavailable"); }
    auto found = app->fonts.find(alias);
    if (found != app->fonts.end()) { CFRelease(found->second); found->second = font; }
    else { app->fonts.emplace(alias, font); }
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
static SQInteger setWindowTitle(HSQUIRRELVM vm);
static void registerApp(HSQUIRRELVM vm) {
    sq_pushroottable(vm); sq_pushstring(vm, "SQApp", -1); sq_newclass(vm, SQFalse);
    sq_settypetag(vm, -1, &appTag);
    sq_pushstring(vm, "constructor", -1); sq_newclosure(vm, appConstructor, 0); sq_newslot(vm, -3, SQFalse);
    sq_pushstring(vm, "loadSystemFont", -1); sq_newclosure(vm, loadSystemFont, 0); sq_newslot(vm, -3, SQFalse);
    sq_pushstring(vm, "defineSoundGroup", -1); sq_newclosure(vm, defineSoundGroup, 0); sq_newslot(vm, -3, SQFalse);
    sq_pushstring(vm, "getMilliTime", -1); sq_newclosure(vm, getMilliTime, 0); sq_newslot(vm, -3, SQFalse);
    sq_pushstring(vm, "getProductName", -1); sq_newclosure(vm, getProductName, 0); sq_newslot(vm, -3, SQFalse);
    sq_pushstring(vm, "setWindowTitle", -1); sq_newclosure(vm, setWindowTitle, 0); sq_newslot(vm, -3, SQFalse);
    sq_newslot(vm, -3, SQFalse); sq_pop(vm, 1);
}

int tn_aes(const uint8_t *data, size_t size, const uint8_t *key, const uint8_t *iv, uint8_t *out, size_t *out_size, int encrypt) {
    return CCCrypt(encrypt ? kCCEncrypt : kCCDecrypt, kCCAlgorithmAES, kCCOptionPKCS7Padding, key, 32, iv, data, size, out, *out_size, out_size);
}
int tn_zstd(const uint8_t *data, size_t size, uint8_t *out, size_t out_size) {
    size_t n = ZSTD_decompress(out, out_size, data, size);
    return ZSTD_isError(n) || n != out_size ? -1 : 0;
}
void tn_sha256(const uint8_t *data, size_t size, uint8_t *out) { CC_SHA256(data, (CC_LONG)size, out); }
struct Context { std::string message; TNLoadScript loader; void *user; std::set<std::string> active; int width; int height; std::string saveRoot; std::string windowTitle; };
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
    char error[4096] = {}; size_t size = 0;
    uint8_t *bytes = context->loader(context->user, path, &size, error, sizeof(error));
    if (!bytes) { context->active.erase(path); return sq_throwerror(vm, error); }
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
static SQInteger screenWidth(HSQUIRRELVM vm) { sq_pushinteger(vm, static_cast<Context *>(sq_getforeignptr(vm))->width); return 1; }
static SQInteger screenHeight(HSQUIRRELVM vm) { sq_pushinteger(vm, static_cast<Context *>(sq_getforeignptr(vm))->height); return 1; }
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
    if (session) { sq_close(session->vm); delete session; }
}
TNSession *tn_session_open(const uint8_t *data, size_t size, int width, int height, TNLoadScript loader, void *user, char *error, size_t capacity) {
    auto *session = new TNSession;
    session->vm = sq_open(1024);
    session->context = Context {{}, loader, user, {}, width, height};
    HSQUIRRELVM vm = session->vm;
    sq_setforeignptr(vm, &session->context);
    sq_setcompilererrorhandler(vm, compileError);
    sq_newclosure(vm, reportError, 0); sq_seterrorhandler(vm);
    registerApp(vm);
    sq_pushroottable(vm); sq_pushstring(vm, "GetSavePathRoot", -1); sq_newclosure(vm, getSavePathRoot, 0); sq_newslot(vm, -3, SQFalse); sq_pop(vm, 1);
    if (loader) {
        sq_pushroottable(vm); sq_pushstring(vm, "Import", -1); sq_newclosure(vm, importScript, 0); sq_newslot(vm, -3, SQFalse);
        sq_pushstring(vm, "IncludeFile", -1); sq_newclosure(vm, importScript, 0); sq_newslot(vm, -3, SQFalse);
        sq_pushstring(vm, "GetScreenWidth", -1); sq_newclosure(vm, screenWidth, 0); sq_newslot(vm, -3, SQFalse);
        sq_pushstring(vm, "GetScreenHeight", -1); sq_newclosure(vm, screenHeight, 0); sq_newslot(vm, -3, SQFalse); sq_pop(vm, 1);
    }
    Input input {data, size, 0};
    SQRESULT result = tn_register_scene(vm);
    if (SQ_SUCCEEDED(result)) result = loadScriptPayload(vm, input, true);
    if (SQ_FAILED(result)) { sessionError(session, error, capacity); tn_session_close(session); return nullptr; }
    return session;
}
const char *tn_session_window_title(TNSession *session) { return session->context.windowTitle.c_str(); }
void tn_session_set_save_root(TNSession *session, const char *path) {
    session->context.saveRoot = path;
}
int tn_session_step(TNSession *session, char *error, size_t capacity) {
    if (session->failed) { sessionError(session, error, capacity); return 1; }
    if (session->finished) return 0;
    HSQUIRRELVM vm = session->vm;
    session->context.message.clear();
    SQRESULT result;
    if (!session->started) {
        session->started = true;
        sq_pushroottable(vm); result = sq_call(vm, 1, SQFalse, SQTrue);
    } else { result = sq_wakeupvm(vm, SQFalse, SQFalse, SQTrue, SQFalse); }
    if (SQ_FAILED(result)) { session->failed = true; sessionError(session, error, capacity); return 1; }
    if (sq_getvmstate(vm) == SQ_VMSTATE_SUSPENDED) return 2;
    session->finished = true;
    return 0;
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
