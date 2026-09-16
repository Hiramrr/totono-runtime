#include <squirrel.h>
#include <string>
#include <vector>
#include <stdexcept>
#include <cstring>
#include <cerrno>
#include <cmath>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>

const std::string &tn_save_root(HSQUIRRELVM vm);
std::vector<uint8_t> tn_load_resource(HSQUIRRELVM vm, const char *path);
namespace {
char fileTag;
struct File {
    std::vector<unsigned char> bytes;
    size_t position = 0;
    bool opened = false;
    bool writable = false;
    int descriptor = -1;
    ~File() { if (descriptor >= 0) ::close(descriptor); }
};
SQInteger release(SQUserPointer p, SQInteger) { delete static_cast<File *>(p); return 0; }
File &instance(HSQUIRRELVM vm) {
    SQUserPointer p = nullptr;
    if (SQ_FAILED(sq_getinstanceup(vm, 1, &p, &fileTag)) || !p) throw std::runtime_error("Invalid SQFile instance");
    return *static_cast<File *>(p);
}
std::string stringArg(HSQUIRRELVM vm, SQInteger index) {
    const SQChar *p = nullptr;
    if (SQ_FAILED(sq_getstring(vm, index, &p)) || strlen(p) != (size_t)sq_getsize(vm, index)) throw std::runtime_error("Expected string without NUL");
    return p;
}
SQInteger integerArg(HSQUIRRELVM vm, SQInteger index) {
    SQInteger value;
    if (sq_gettype(vm, index) != OT_INTEGER || SQ_FAILED(sq_getinteger(vm, index, &value))) throw std::runtime_error("Expected integer");
    return value;
}
struct Descriptor { int value; ~Descriptor() { if (value >= 0) ::close(value); } };
// Walk each path component with O_NOFOLLOW. Saves cannot read through symlinks.
int openSave(const std::string &root, const std::string &path, int flags = O_RDONLY) {
    if (root.empty() || root[0] != '/' || path.compare(0, root.size() + 1, root + "/") != 0)
        throw std::runtime_error("SQFile path must be below the configured save root");
    std::vector<std::string> parts;
    size_t start = root.size() + 1;
    while (start <= path.size()) {
        size_t end = path.find('/', start);
        auto part = path.substr(start, end == std::string::npos ? end : end - start);
        if (part.empty() || part == "." || part == ".." || part.find('\\') != std::string::npos) throw std::runtime_error("Unsafe SQFile path");
        parts.push_back(part);
        if (end == std::string::npos) break;
        start = end + 1;
    }
    // The host chooses the root. Resolve its system symlinks, then forbid symlinks beneath it.
    Descriptor directory {::open(root.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC)};
    if (directory.value < 0) {
        if (errno == ENOENT) return -1;
        throw std::runtime_error("Cannot open configured save root");
    }
    for (size_t i = 0; i < parts.size(); ++i) {
        int openFlags = i + 1 < parts.size() ? O_RDONLY | O_DIRECTORY : flags;
        int fd = openat(directory.value, parts[i].c_str(), openFlags | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK, 0600);
        if (fd < 0) {
            if (errno == ENOENT) return -1;
            throw std::runtime_error("Cannot open save path: " + std::string(strerror(errno)));
        }
        if (i + 1 == parts.size()) return fd;
        ::close(directory.value); directory.value = fd;
    }
    throw std::runtime_error("Invalid save path");
}
void makeDirectory(const std::string &root, const std::string &path) {
    if (root.empty() || root[0] != '/' || path.size() > 4096 ||
        (path != root && path.compare(0, root.size() + 1, root + "/") != 0))
        throw std::runtime_error("Directory path must be inside the configured save root");
    Descriptor directory {::open("/", O_RDONLY | O_DIRECTORY | O_CLOEXEC)};
    if (directory.value < 0) throw std::runtime_error("Cannot open filesystem root");
    size_t start = 1;
    while (start <= root.size()) {
        size_t end = root.find('/', start);
        auto part = root.substr(start, end == std::string::npos ? end : end - start);
        if (part.empty() || part == "." || part == ".." || part.find('\\') != std::string::npos)
            throw std::runtime_error("Unsafe directory path");
        if (mkdirat(directory.value, part.c_str(), 0700) && errno != EEXIST)
            throw std::runtime_error("Cannot create save directory: " + std::string(strerror(errno)));
        int next = openat(directory.value, part.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
        if (next < 0) throw std::runtime_error("Cannot open save directory: " + std::string(strerror(errno)));
        ::close(directory.value); directory.value = next;
        if (end == std::string::npos) break;
        start = end + 1;
    }
    if (path == root) return;
    start = root.size() + 1;
    while (start <= path.size()) {
        size_t end = path.find('/', start);
        auto part = path.substr(start, end == std::string::npos ? end : end - start);
        if (part.empty() || part == "." || part == ".." || part.find('\\') != std::string::npos)
            throw std::runtime_error("Unsafe directory path");
        if (mkdirat(directory.value, part.c_str(), 0700) && errno != EEXIST)
            throw std::runtime_error("Cannot create save directory: " + std::string(strerror(errno)));
        int next = openat(directory.value, part.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
        if (next < 0) throw std::runtime_error("Cannot open save directory: " + std::string(strerror(errno)));
        ::close(directory.value); directory.value = next;
        if (end == std::string::npos) break;
        start = end + 1;
    }
}
SQInteger createDirectory(HSQUIRRELVM vm) {
    if (sq_gettop(vm) != 2) throw std::runtime_error("SQApp.createDirectory expects one path");
    makeDirectory(tn_save_root(vm), stringArg(vm, 2));
    sq_pushinteger(vm, 0); return 1;
}
SQInteger construct(HSQUIRRELVM vm) {
    if (sq_gettop(vm) != 2) throw std::runtime_error("SQFile expects a name");
    auto name = stringArg(vm, 2);
    if (name.empty() || name.size() > 256) throw std::runtime_error("Invalid SQFile name");
    SQUserPointer p = nullptr;
    if (SQ_FAILED(sq_getinstanceup(vm, 1, &p, &fileTag)) || p) throw std::runtime_error("SQFile already initialized");
    sq_setinstanceup(vm, 1, new File); sq_setreleasehook(vm, 1, release); return 0;
}
SQInteger openFile(HSQUIRRELVM vm) {
    auto &file = instance(vm);
    if (sq_gettop(vm) != 4 || file.opened) throw std::runtime_error("SQFile.open expects path, mode, encoding flag on a closed file");
    auto path = stringArg(vm, 2); auto mode = integerArg(vm, 3), encoded = integerArg(vm, 4);
    if (mode != 0 && mode != 1) throw std::runtime_error("Unsupported SQFile open mode");
    if (encoded != 0 && encoded != 1) throw std::runtime_error("Invalid SQFile encoding flag");
    auto root = tn_save_root(vm);
    bool local = !root.empty() && root[0] == '/' && path.compare(0, root.size() + 1, root + "/") == 0;
    if (mode == 0 && !local && !path.empty() && path[0] != '/') {
        // ponytail: existence probes (voice files) address archived game resources through the file API; missing maps to -1 like absent saves.
        try {
            auto bytes = tn_load_resource(vm, path.c_str());
            if (bytes.size() > 64 * 1024 * 1024) throw std::runtime_error("Resource exceeds file read limit");
            file.bytes.assign(bytes.begin(), bytes.end());
        } catch (...) { sq_pushinteger(vm, -1); return 1; }
        file.position = 0; file.opened = true;
        sq_pushinteger(vm, 0); return 1;
    }
    Descriptor fd {openSave(root, path, mode == 0 ? O_RDONLY : O_WRONLY | O_CREAT | O_TRUNC)};
    if (fd.value < 0) { sq_pushinteger(vm, -1); return 1; }
    struct stat info;
    if (fstat(fd.value, &info) || !S_ISREG(info.st_mode) || info.st_size < 0 || info.st_size > 64 * 1024 * 1024)
        throw std::runtime_error("Save must be a regular file of at most 64 MiB");
    if (mode == 1) {
        file.descriptor = fd.value; fd.value = -1; file.position = 0; file.opened = true; file.writable = true;
        sq_pushinteger(vm, 0); return 1;
    }
    std::vector<unsigned char> bytes((size_t)info.st_size);
    size_t position = 0;
    while (position < bytes.size()) {
        auto count = ::read(fd.value, bytes.data() + position, bytes.size() - position);
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) throw std::runtime_error("Save read failed or file changed during read");
        position += count;
    }
    file.bytes.swap(bytes); file.position = 0; file.opened = true;
    sq_pushinteger(vm, 0); return 1;
}
SQInteger closeFile(HSQUIRRELVM vm) {
    if (sq_gettop(vm) != 1) throw std::runtime_error("SQFile.close expects no arguments");
    auto &file = instance(vm);
    if (file.descriptor >= 0) { if (::close(file.descriptor)) throw std::runtime_error("Save close failed"); file.descriptor = -1; }
    file.bytes.clear(); file.position = 0; file.opened = false; file.writable = false; return 0;
}
File &opened(HSQUIRRELVM vm) {
    auto &file = instance(vm); if (!file.opened) throw std::runtime_error("SQFile is closed"); return file;
}
SQInteger size(HSQUIRRELVM vm) {
    if (sq_gettop(vm) != 1) throw std::runtime_error("SQFile.getFileSize expects no arguments");
    auto &file = opened(vm); sq_pushinteger(vm, file.writable ? file.position : file.bytes.size()); return 1;
}
uint32_t readWord(HSQUIRRELVM vm) {
    if (sq_gettop(vm) != 1) throw std::runtime_error("SQFile numeric read expects no arguments");
    auto &file = opened(vm); if (file.writable) throw std::runtime_error("SQFile is open for writing");
    if (file.bytes.size() - file.position < 4) throw std::runtime_error("Truncated SQFile numeric value");
    const auto *p = file.bytes.data() + file.position;
    uint32_t word = uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24;
    file.position += 4; return word;
}
SQInteger readInteger(HSQUIRRELVM vm) { sq_pushinteger(vm, (int32_t)readWord(vm)); return 1; }
SQInteger readFloat(HSQUIRRELVM vm) { auto word = readWord(vm); float value; memcpy(&value, &word, 4); sq_pushfloat(vm, value); return 1; }
SQInteger readString(HSQUIRRELVM vm) {
    if (sq_gettop(vm) != 2) throw std::runtime_error("SQFile.readString expects one flag");
    auto &file = opened(vm); auto flag = integerArg(vm, 2);
    if (file.writable || (flag != 0 && flag != 1)) throw std::runtime_error("Invalid SQFile string read");
    auto end = file.position;
    while (end < file.bytes.size() && file.bytes[end]) ++end;
    if (end == file.bytes.size()) throw std::runtime_error("Unterminated SQFile string");
    sq_pushstring(vm, reinterpret_cast<const char *>(file.bytes.data() + file.position), end - file.position); file.position = end + 1; return 1;
}
void writeBytes(HSQUIRRELVM vm, const void *bytes, size_t count) {
    auto &file = opened(vm);
    if (!file.writable || count > 64 * 1024 * 1024 - file.position) throw std::runtime_error("Invalid SQFile write");
    const auto *p = static_cast<const unsigned char *>(bytes); size_t written = 0;
    while (written < count) {
        auto n = ::write(file.descriptor, p + written, count - written);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) throw std::runtime_error("Save write failed");
        written += n;
    }
    file.position += count;
}
SQInteger writeString(HSQUIRRELVM vm) {
    if (sq_gettop(vm) != 2 && sq_gettop(vm) != 3) throw std::runtime_error("SQFile.writeString expects text and an optional terminator flag");
    const SQChar *text = nullptr; if (SQ_FAILED(sq_getstring(vm, 2, &text))) throw std::runtime_error("Expected string");
    auto terminate = sq_gettop(vm) == 3 ? integerArg(vm, 3) : 1;
    if (terminate != 0 && terminate != 1) throw std::runtime_error("Invalid SQFile string terminator flag");
    writeBytes(vm, text, sq_getsize(vm, 2));
    if (terminate) { const char zero = 0; writeBytes(vm, &zero, 1); }
    sq_pushinteger(vm, 0); return 1;
}
SQInteger writeInteger(HSQUIRRELVM vm) {
    if (sq_gettop(vm) != 2) throw std::runtime_error("SQFile.writeInteger expects one integer");
    uint32_t word = uint32_t(integerArg(vm, 2)); unsigned char bytes[] = {static_cast<unsigned char>(word), static_cast<unsigned char>(word >> 8), static_cast<unsigned char>(word >> 16), static_cast<unsigned char>(word >> 24)};
    writeBytes(vm, bytes, sizeof(bytes)); sq_pushinteger(vm, 0); return 1;
}
SQInteger writeFloat(HSQUIRRELVM vm) {
    SQFloat value; if (sq_gettop(vm) != 2 || SQ_FAILED(sq_getfloat(vm, 2, &value)) || !std::isfinite(value)) throw std::runtime_error("SQFile.writeFloat expects one finite number");
    uint32_t word; float stored = value; memcpy(&word, &stored, 4); unsigned char bytes[] = {static_cast<unsigned char>(word), static_cast<unsigned char>(word >> 8), static_cast<unsigned char>(word >> 16), static_cast<unsigned char>(word >> 24)};
    writeBytes(vm, bytes, sizeof(bytes)); sq_pushinteger(vm, 0); return 1;
}
template<int origin> SQInteger seek(HSQUIRRELVM vm) {
    if (sq_gettop(vm) != 2) throw std::runtime_error("SQFile seek expects an offset");
    auto &file = opened(vm); if (file.writable) throw std::runtime_error("Seeking a writable SQFile is not implemented"); auto offset = integerArg(vm, 2);
    SQInteger base = origin == 0 ? 0 : origin == 1 ? file.position : file.bytes.size();
    if (offset < -base || offset > SQInteger(file.bytes.size()) - base) throw std::runtime_error("SQFile seek outside file");
    file.position = base + offset; sq_pushinteger(vm, 0); return 1;
}
template<SQFUNCTION function> SQInteger checked(HSQUIRRELVM vm) {
    try { return function(vm); } catch (const std::exception &error) { return sq_throwerror(vm, error.what()); }
}
SQInteger deleteSaveFile(HSQUIRRELVM vm) {
    if (sq_gettop(vm) != 2) throw std::runtime_error("FileDelete expects one path");
    auto path = stringArg(vm, 2);
    auto root = tn_save_root(vm);
    if (root.empty() || root[0] != '/' || path.compare(0, root.size() + 1, root + "/") != 0)
        throw std::runtime_error("FileDelete path must be below the configured save root");
    std::vector<std::string> parts;
    size_t start = root.size() + 1;
    while (start <= path.size()) {
        size_t end = path.find('/', start);
        auto part = path.substr(start, end == std::string::npos ? end : end - start);
        if (part.empty() || part == "." || part == ".." || part.find('\\') != std::string::npos) throw std::runtime_error("Unsafe FileDelete path");
        parts.push_back(part);
        if (end == std::string::npos) break;
        start = end + 1;
    }
    // ponytail: same O_NOFOLLOW walk as openSave; missing files report -1 like SQFile.open instead of throwing.
    Descriptor directory {::open(root.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC)};
    if (directory.value < 0) {
        if (errno == ENOENT) { sq_pushinteger(vm, -1); return 1; }
        throw std::runtime_error("Cannot open configured save root");
    }
    for (size_t i = 0; i + 1 < parts.size(); ++i) {
        int next = openat(directory.value, parts[i].c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
        if (next < 0) {
            if (errno == ENOENT) { sq_pushinteger(vm, -1); return 1; }
            throw std::runtime_error("Cannot open save path: " + std::string(strerror(errno)));
        }
        ::close(directory.value); directory.value = next;
    }
    if (::unlinkat(directory.value, parts.back().c_str(), 0)) {
        if (errno == ENOENT) { sq_pushinteger(vm, -1); return 1; }
        throw std::runtime_error("Cannot delete save file: " + std::string(strerror(errno)));
    }
    sq_pushinteger(vm, 0); return 1;
}
} // namespace
std::vector<uint8_t> tn_read_save_url(HSQUIRRELVM vm, const char *url) {
    // ponytail: save thumbnails arrive as file:///absolute URLs; disk reads stay under the save root.
    std::string path(url + 7);
    auto first = path.find_first_not_of('/');
    if (first == std::string::npos) throw std::runtime_error("Invalid file URL");
    path = "/" + path.substr(first);
    Descriptor fd {openSave(tn_save_root(vm), path)};
    if (fd.value < 0) throw std::runtime_error("Missing save file: " + path);
    struct stat info;
    if (fstat(fd.value, &info) || !S_ISREG(info.st_mode) || info.st_size < 0 || info.st_size > 64 * 1024 * 1024)
        throw std::runtime_error("Save file must be a regular file of at most 64 MiB");
    std::vector<uint8_t> bytes((size_t)info.st_size);
    size_t position = 0;
    while (position < bytes.size()) {
        auto count = ::read(fd.value, bytes.data() + position, bytes.size() - position);
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) throw std::runtime_error("Save read failed or file changed during read");
        position += count;
    }
    return bytes;
}
int tn_open_save_write(HSQUIRRELVM vm, const char *path) {
    if (!path || !*path) throw std::runtime_error("Invalid save image path");
    Descriptor fd {openSave(tn_save_root(vm), path, O_WRONLY | O_CREAT | O_TRUNC)};
    if (fd.value < 0) throw std::runtime_error("Cannot open save image path");
    int out = fd.value; fd.value = -1; return out;
}
void tn_register_file(HSQUIRRELVM vm) {
    sq_pushroottable(vm); sq_pushstring(vm, "SQFile", -1); sq_newclass(vm, SQFalse); sq_settypetag(vm, -1, &fileTag);
    struct Method { const char *name; SQFUNCTION function; };
    const Method methods[] = {{"constructor", checked<construct>}, {"open", checked<openFile>}, {"close", checked<closeFile>}, {"getFileSize", checked<size>}, {"readString", checked<readString>}, {"readInteger", checked<readInteger>}, {"readFloat", checked<readFloat>}, {"writeString", checked<writeString>}, {"writeText", checked<writeString>}, {"writeInteger", checked<writeInteger>}, {"writeFloat", checked<writeFloat>}, {"seekStart", checked<seek<0>>}, {"seek", checked<seek<1>>}, {"seekEnd", checked<seek<2>>}};
    for (auto method : methods) { sq_pushstring(vm, method.name, -1); sq_newclosure(vm, method.function, 0); sq_newslot(vm, -3, SQFalse); }
    sq_newslot(vm, -3, SQFalse); sq_pop(vm, 1);
    sq_pushroottable(vm); sq_pushstring(vm, "SQApp", -1); sq_get(vm, -2);
    sq_pushstring(vm, "createDirectory", -1); sq_newclosure(vm, checked<createDirectory>, 0); sq_newslot(vm, -3, SQFalse);
    sq_pop(vm, 2);
    sq_pushroottable(vm); sq_pushstring(vm, "FileDelete", -1); sq_newclosure(vm, checked<deleteSaveFile>, 0); sq_newslot(vm, -3, SQFalse); sq_pop(vm, 1);
}
