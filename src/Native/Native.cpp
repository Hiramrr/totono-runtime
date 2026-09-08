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

int tn_aes(const uint8_t *data, size_t size, const uint8_t *key, const uint8_t *iv, uint8_t *out, size_t *out_size, int encrypt) {
    return CCCrypt(encrypt ? kCCEncrypt : kCCDecrypt, kCCAlgorithmAES, kCCOptionPKCS7Padding, key, 32, iv, data, size, out, *out_size, out_size);
}
int tn_zstd(const uint8_t *data, size_t size, uint8_t *out, size_t out_size) {
    size_t n = ZSTD_decompress(out, out_size, data, size);
    return ZSTD_isError(n) || n != out_size ? -1 : 0;
}
void tn_sha256(const uint8_t *data, size_t size, uint8_t *out) { CC_SHA256(data, (CC_LONG)size, out); }
struct Context { std::string message; TNLoadScript loader; void *user; std::set<std::string> active; int width; int height; };
struct Input { const uint8_t *p; size_t size; size_t offset; };
static SQInteger readClosure(SQUserPointer ptr, SQUserPointer out, SQInteger count) {
    Input *in = static_cast<Input *>(ptr);
    if (count < 0 || (size_t)count > in->size - in->offset) return -1;
    memcpy(out, in->p + in->offset, count); in->offset += count; return count;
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
    if (sq_gettop(vm) != 2 || SQ_FAILED(sq_getstring(vm, 2, &path))) return sq_throwerror(vm, "Import expects exactly one path");
    if (context->active.size() >= 64 || !context->active.insert(path).second) return sq_throwerror(vm, "Recursive Import cycle or depth limit");
    char error[4096] = {}; size_t size = 0;
    uint8_t *bytes = context->loader(context->user, path, &size, error, sizeof(error));
    if (!bytes) { context->active.erase(path); return sq_throwerror(vm, error); }
    Input input {bytes, size, 0};
    SQRESULT result = sq_readclosure(vm, readClosure, &input); free(bytes);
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
static SQInteger screenWidth(HSQUIRRELVM vm) { sq_pushinteger(vm, static_cast<Context *>(sq_getforeignptr(vm))->width); return 1; }
static SQInteger screenHeight(HSQUIRRELVM vm) { sq_pushinteger(vm, static_cast<Context *>(sq_getforeignptr(vm))->height); return 1; }
int tn_squirrel(const uint8_t *data, size_t size, int execute, int width, int height, TNLoadScript loader, void *user, char *error, size_t capacity) {
    HSQUIRRELVM vm = sq_open(1024);
    Context context {{}, loader, user, {}, width, height};
    std::string &message = context.message;
    sq_setforeignptr(vm, &context);
    sq_setcompilererrorhandler(vm, compileError);
    sq_newclosure(vm, reportError, 0); sq_seterrorhandler(vm);
    if (loader) {
        sq_pushroottable(vm); sq_pushstring(vm, "Import", -1); sq_newclosure(vm, importScript, 0); sq_newslot(vm, -3, SQFalse);
        sq_pushstring(vm, "GetScreenWidth", -1); sq_newclosure(vm, screenWidth, 0); sq_newslot(vm, -3, SQFalse);
        sq_pushstring(vm, "GetScreenHeight", -1); sq_newclosure(vm, screenHeight, 0); sq_newslot(vm, -3, SQFalse); sq_pop(vm, 1);
    }
    Input input {data, size, 0};
    SQRESULT result = sq_readclosure(vm, readClosure, &input);
    if (SQ_SUCCEEDED(result) && execute) { sq_pushroottable(vm); result = sq_call(vm, 1, SQFalse, SQTrue); }
    if (SQ_FAILED(result) && message.empty()) {
        sq_getlasterror(vm); const SQChar *detail = nullptr;
        if (SQ_SUCCEEDED(sq_getstring(vm, -1, &detail))) message = detail;
        else message = "Squirrel load or execution failed";
    }
    if (capacity) { strncpy(error, message.c_str(), capacity - 1); error[capacity - 1] = 0; }
    sq_close(vm); return SQ_SUCCEEDED(result) ? 0 : 1;
}
