#import <AVFoundation/AVFoundation.h>
#include <squirrel.h>
#include <vector>
#include <string>
#include <stdexcept>
#include <cmath>
#include <map>
#include <set>
#include <algorithm>
#include <cstdio>
#include <TargetConditionals.h>

#if TARGET_OS_IPHONE
// Logged once: the iOS host shows the warning so a silent game is not mistaken for a crash.
static void tn_note_undecodable_audio(const char *why) {
    static bool noted = false;
    if (noted) return;
    noted = true;
    std::fprintf(stderr, "Totono: Ogg Vorbis audio not decodable on this system (%s); sounds stay silent.\n", why);
}
// Length of an Ogg Vorbis stream from its pages alone: the last page's granule position counts samples,
// and the identification header holds the sample rate.
static double oggSeconds(const std::vector<uint8_t> &b) {
    if (b.size() < 64) return 0;
    uint32_t rate = 0;
    for (size_t i = 0; i + 16 < b.size() && i < 4096; ++i)
        if (b[i] == 1 && memcmp(&b[i + 1], "vorbis", 6) == 0) { memcpy(&rate, &b[i + 12], 4); break; }
    if (rate == 0) return 0;
    for (size_t i = b.size() - 27; i > 0; --i)
        if (memcmp(&b[i], "OggS", 4) == 0) {
            int64_t granule = 0; memcpy(&granule, &b[i + 6], 8);
            return granule > 0 ? double(granule) / rate : 0;
        }
    return 0;
}
#endif

std::vector<uint8_t> tn_load_resource(HSQUIRRELVM vm, const char *path);
std::vector<void *> &tn_sounds(HSQUIRRELVM vm);
std::map<int,double> &tn_type_volumes(HSQUIRRELVM vm);
std::map<std::string,double> &tn_group_volumes(HSQUIRRELVM vm);
namespace {
char soundTag;
struct SoundAction {
    double value, from, target, duration = 0, elapsed = 0;
    int tempo = 0;
    explicit SoundAction(double initial) : value(initial), from(initial), target(initial) {}
    void set(double destination, double milliseconds, double curve) {
        if (milliseconds < 0 || milliseconds > 86400000 || curve != std::floor(curve) || curve < 0 || curve > 60)
            throw std::runtime_error("Unsupported sound duration or tempo");
        from = value; target = destination; duration = milliseconds; elapsed = 0; tempo = (int)curve;
        if (duration == 0) value = target;
    }
    void setElapsed(double milliseconds) {
        if (milliseconds < 0 || milliseconds > 86400000) throw std::runtime_error("Invalid sound timer");
        elapsed = duration > 0 ? std::min(milliseconds, duration) : milliseconds;
        if (duration > 0) {
            double factor = elapsed / duration;
            if (tempo == 0 || tempo == 4) { }
            else if (tempo & 1) factor *= factor;
            else factor = 1 - (1 - factor) * (1 - factor);
            value = from + (target - from) * factor;
        }
    }
    bool advance(double milliseconds) {
        if (elapsed >= duration) return false;
        elapsed = std::min(duration, elapsed + milliseconds);
        double factor = elapsed / duration;
        // ponytail: same Axl/Dxl 0...60 easing approximation as sprites; exact curves need an engine capture.
        if (tempo == 0 || tempo == 4) { }
        else if (tempo & 1) factor *= factor;
        else factor = 1 - (1 - factor) * (1 - factor);
        value = from + (target - from) * factor;
        return true;
    }
};
struct Sound {
    AVAudioPlayer *player = nil;
    std::string name;
    // Ogg streams stay compressed until they first play: the scripts preload every music track at boot,
    // and decoding all of them up front cost about 1 GB and several seconds.
    NSData *encoded = nil;
    // An iOS build whose system cannot decode Ogg Vorbis keeps the sound silent instead of stopping the story.
    bool undecodable = false;
    double duration = 0, startAt = 0;
    NSInteger playerLoops = 0;
    std::vector<void *> *registry = nullptr;
    std::map<std::string,double> *groupVolumes = nullptr;
    std::set<std::string> groups;
    std::map<int,double> *typeVolumes = nullptr;
    SoundAction volume{1}, pan{0}, frequency{1};
    bool paused = false;
    void applyVolume() {
        double value=volume.value;
        for(const auto &name:groups) {auto it=groupVolumes->find(name);if(it!=groupVolumes->end())value*=it->second;}
        for(auto category:{type,99}) {auto it=typeVolumes->find(category);if(it!=typeVolumes->end())value*=it->second;}
        player.volume=value;
    }
    double timeScale = 1;
    int type = -1;
    int loopCount = 1, repeats = 0;
    double loopStart = 0, loopEnd = 0;
    // ponytail: effect/analysis parameters are validated and stored; no DSP or PCM metering yet.
    double echoMix = 0, echoFeedback = 0, echoLeftDelay = 0, echoRightDelay = 0;
    SQInteger echoPanDelay = 0, reverbType = 0;
    double fadeInTime = 0, fadeOutTime = 0;
    SQInteger fadeInTempo = 0, fadeOutTempo = 0;
    NSTimer *loopTimer = nil;
    ~Sound() { [loopTimer invalidate]; [player stop]; if(registry)registry->erase(std::remove(registry->begin(),registry->end(),this),registry->end()); }
    void updateLoop() {
        if (!player.playing || paused || loopEnd == 0 || repeats == 0) return;
        auto position = player.currentTime;
        if (position >= loopEnd) {
            player.currentTime = loopStart + fmod(position - loopEnd, loopEnd - loopStart);
            if (repeats > 0) --repeats;
        }
    }
    void startLoopTimer() {
        [loopTimer invalidate]; loopTimer = nil;
        if (loopEnd == 0 || repeats == 0) return;
        // ponytail: main-run-loop seeking can introduce a short audio discontinuity.
        // Replace with PCM buffer scheduling for sample-accurate segment loops.
        loopTimer = [NSTimer timerWithTimeInterval:0.005 repeats:YES block:^(NSTimer *) { updateLoop(); }];
        [[NSRunLoop mainRunLoop] addTimer:loopTimer forMode:NSRunLoopCommonModes];
    }
};
SQInteger release(SQUserPointer p, SQInteger) { delete static_cast<Sound *>(p); return 0; }
Sound &sound(HSQUIRRELVM vm) {
    SQUserPointer p = nullptr;
    if (SQ_FAILED(sq_getinstanceup(vm, 1, &p, &soundTag)) || !p) throw std::runtime_error("Invalid SQSound instance");
    return *static_cast<Sound *>(p);
}
Sound &loaded(HSQUIRRELVM vm) { auto &s = sound(vm); if (!s.player && !s.encoded) throw std::runtime_error("SQSound is not loaded"); return s; }
void args(HSQUIRRELVM vm, int n) { if (sq_gettop(vm) != n + 1) throw std::runtime_error("Wrong SQSound argument count"); }
const char *text(HSQUIRRELVM vm, int n) {
    const char *p = nullptr;
    if (SQ_FAILED(sq_getstring(vm, n, &p)) || strlen(p) != (size_t)sq_getsize(vm, n)) throw std::runtime_error("Expected string without NUL");
    return p;
}
double number(HSQUIRRELVM vm, int n) {
    if (sq_gettype(vm, n) == OT_INTEGER) { SQInteger value; sq_getinteger(vm, n, &value); return value; }
    SQFloat value;
    if ((sq_gettype(vm, n) != OT_FLOAT && sq_gettype(vm, n) != OT_INTEGER) || SQ_FAILED(sq_getfloat(vm, n, &value)) || !std::isfinite(value)) throw std::runtime_error("Expected finite number");
    return value;
}
double optNumber(HSQUIRRELVM vm, int n, double def) {
    if (sq_gettype(vm, n) == OT_NULL) return def;
    return number(vm, n);
}
float clampRate(double value) {
    if (!std::isfinite(value)) return 1.0f;
    if (value < 0.5) return 0.5f;
    if (value > 2.0) return 2.0f;
    return (float)value;
}
SQInteger construct(HSQUIRRELVM vm) {
    args(vm, 1); auto name = text(vm, 2);
    if (!*name || strlen(name) > 256) throw std::runtime_error("Invalid sound name");
    SQUserPointer p = nullptr;
    if (SQ_FAILED(sq_getinstanceup(vm, 1, &p, &soundTag)) || p) throw std::runtime_error("SQSound already initialized");
    auto &registry=tn_sounds(vm);
    if(registry.size()>=512)throw std::runtime_error("Sound instance limit reached");
    auto s=new Sound;s->name=name;s->registry=&registry;s->groupVolumes=&tn_group_volumes(vm);s->typeVolumes=&tn_type_volumes(vm);registry.push_back(s);
    sq_setinstanceup(vm, 1, s); sq_setreleasehook(vm, 1, release); return 0;
}
// AVAudioPlayer parses Ogg headers but cannot play them, so an Ogg stream is decoded through AVAudioFile into a PCM WAV.
// With headerOnly the stream is only opened and measured.
NSData *decodeOgg(NSData *data, bool headerOnly, double &seconds) {
    NSError *error = nil;
            NSString *tmp = [[NSTemporaryDirectory() stringByAppendingPathComponent:[[NSUUID UUID] UUIDString]] stringByAppendingPathExtension:@"ogg"];
            if (![data writeToFile:tmp atomically:YES]) throw std::runtime_error("Cannot stage Ogg for decode");
            @try {
                AVAudioFile *file = [[AVAudioFile alloc] initForReading:[NSURL fileURLWithPath:tmp] error:&error];
                if (!file) throw std::runtime_error(error ? [[error localizedDescription] UTF8String] : "Ogg open failed");
                if (file.length <= 0 || file.length > 64 * 1024 * 1024) throw std::runtime_error("Ogg frame count out of range");
                seconds = file.length / file.fileFormat.sampleRate;
                if (headerOnly) return nil;
                AVAudioFormat *pcm = [[AVAudioFormat alloc] initWithCommonFormat:AVAudioPCMFormatFloat32 sampleRate:file.fileFormat.sampleRate channels:file.fileFormat.channelCount interleaved:NO];
                if (!pcm) throw std::runtime_error("Cannot describe PCM output");
                AVAudioPCMBuffer *buffer = [[AVAudioPCMBuffer alloc] initWithPCMFormat:pcm frameCapacity:(AVAudioFrameCount)file.length];
                if (!buffer || ![file readIntoBuffer:buffer error:&error]) throw std::runtime_error(error ? [[error localizedDescription] UTF8String] : "Ogg decode failed");
                uint32_t frames = buffer.frameLength, channels = pcm.channelCount;
                if (frames == 0 || channels < 1 || channels > 8) throw std::runtime_error("Decoded Ogg has no audio");
                uint32_t rate = (uint32_t)pcm.sampleRate, blockAlign = channels * 2, byteRate = rate * blockAlign, dataBytes = frames * blockAlign;
                NSMutableData *wav = [NSMutableData dataWithCapacity:44 + dataBytes];
                uint8_t header[44] = {};
                memcpy(header, "RIFF", 4);
                uint32_t chunk = 36 + dataBytes; memcpy(header + 4, &chunk, 4);
                memcpy(header + 8, "WAVEfmt ", 8);
                uint32_t sub = 16; memcpy(header + 16, &sub, 4);
                uint16_t audio = 1; memcpy(header + 20, &audio, 2);
                memcpy(header + 22, &channels, 2); memcpy(header + 24, &rate, 4);
                memcpy(header + 28, &byteRate, 4); memcpy(header + 32, &blockAlign, 2);
                uint16_t bits = 16; memcpy(header + 34, &bits, 2);
                memcpy(header + 36, "data", 4); memcpy(header + 40, &dataBytes, 4);
                [wav appendBytes:header length:44];
                int16_t *out = (int16_t *)malloc(dataBytes);
                if (!out) throw std::runtime_error("PCM staging failed");
                @try {
                    float *const *planes = (float *const *)buffer.floatChannelData;
                    if (!planes) throw std::runtime_error("Decoded Ogg has no channel data");
                    for (uint32_t f = 0; f < frames; ++f)
                        for (uint32_t c = 0; c < channels; ++c) {
                            float v = planes[c][f];
                            if (!isfinite(v)) v = 0;
                            v = v < -1 ? -1 : v > 1 ? 1 : v;
                            out[f * channels + c] = (int16_t)lroundf(v * 32767);
                        }
                    [wav appendBytes:out length:dataBytes];
                } @finally {
                    free(out);
                }
                return wav;
            } @finally {
                [[NSFileManager defaultManager] removeItemAtPath:tmp error:nil];
            }
}
// Builds the player on first use and applies everything the scripts configured while the stream was still compressed.
AVAudioPlayer *ensurePlayer(Sound &s) {
    if (s.player) return s.player;
    if (!s.encoded) throw std::runtime_error("SQSound is not loaded");
    @autoreleasepool {
        NSError *error = nil; double seconds = 0;
        AVAudioPlayer *p = [[AVAudioPlayer alloc] initWithData:decodeOgg(s.encoded, false, seconds) error:&error];
        if (!p) throw std::runtime_error(error ? [[error localizedDescription] UTF8String] : "Audio decoding failed");
        p.enableRate = YES; p.rate = clampRate(s.frequency.value); p.numberOfLoops = s.playerLoops;
        s.player = p; s.applyVolume(); p.pan = s.pan.value; p.currentTime = s.startAt;
    }
    return s.player;
}
// A stopped music track gives its decoded PCM back; it is decoded again the next time it plays.
void halt(Sound &s) {
    [s.player stop]; s.player.currentTime = 0; s.startAt = 0; s.paused = false;
    [s.loopTimer invalidate]; s.loopTimer = nil;
    if (s.encoded && s.duration > 20) s.player = nil;
}
SQInteger load(HSQUIRRELVM vm) {
    args(vm, 1); auto &s = sound(vm); auto bytes = tn_load_resource(vm, text(vm, 2));
    @autoreleasepool {
        NSError *error = nil;
        NSData *data = [NSData dataWithBytes:bytes.data() length:bytes.size()];
        AVAudioPlayer *p = nil; double seconds = 0;
        bool undecodable = false;
        if (bytes.size() >= 4 && bytes[0] == 'O' && bytes[1] == 'g' && bytes[2] == 'g' && bytes[3] == 'S') {
#if TARGET_OS_IPHONE
            try { decodeOgg(data, true, seconds); }
            catch (const std::runtime_error &e) { undecodable = true; seconds = oggSeconds(bytes); tn_note_undecodable_audio(e.what()); }
#else
            decodeOgg(data, true, seconds);
#endif
        }
        else {
            p = [[AVAudioPlayer alloc] initWithData:data error:&error];
            if (!p) throw std::runtime_error(error ? [[error localizedDescription] UTF8String] : "Audio decoding failed");
            p.enableRate = YES; p.rate = clampRate(s.frequency.value); seconds = p.duration; data = nil;
        }
        [s.player stop]; s.player = p; s.encoded = data; s.undecodable = undecodable; s.duration = seconds; s.startAt = 0; s.playerLoops = 0;
        s.paused = false; [s.loopTimer invalidate]; s.loopTimer = nil; s.loopStart = 0; s.loopEnd = 0; s.loopCount = 1; s.repeats = 0; s.applyVolume(); s.player.pan = s.pan.value;
    }
    sq_pushinteger(vm, 0); return 1;
}
SQInteger play(HSQUIRRELVM vm) {
    args(vm, 0); auto &s = loaded(vm);
    if (!s.paused) s.repeats = s.loopCount < 0 ? -1 : std::max(0, s.loopCount - 1);
    // TOTONO_SILENT keeps diagnostic and test runs off the speakers: sounds load and validate but never start, so waits on them end at once.
    static const bool silent = getenv("TOTONO_SILENT") != nullptr;
    if (!silent && !s.undecodable && ![ensurePlayer(s) play]) throw std::runtime_error("Audio playback failed");
    s.paused = false; s.startLoopTimer(); return 0;
}
SQInteger stop(HSQUIRRELVM vm) { args(vm, 0); halt(loaded(vm)); return 0; }
SQInteger pause(HSQUIRRELVM vm) { args(vm, 0); auto &s = loaded(vm); if (s.player.playing) { [s.player pause]; s.paused = true; } return 0; }
SQInteger resume(HSQUIRRELVM vm) { args(vm, 0); if (sound(vm).paused) return play(vm); return 0; }
SQInteger playing(HSQUIRRELVM vm) { args(vm, 0); sq_pushbool(vm, sound(vm).player.playing); return 1; }
SQInteger paused(HSQUIRRELVM vm) { args(vm, 0); sq_pushbool(vm, sound(vm).paused); return 1; }
SQInteger loop(HSQUIRRELVM vm) {
    args(vm, 3); auto count = number(vm, 2), start = number(vm, 3), end = number(vm, 4);
    auto &s = loaded(vm);
    if (count != floor(count) || count < -1 || count > 100000 || start < 0 || end < 0 ||
        ((start != 0 || end != 0) && (end <= start || end > s.duration * 1000))) throw std::runtime_error("Invalid sound loop range or count");
    s.loopStart = start / 1000; s.loopEnd = end / 1000; s.loopCount = count;
    s.repeats = count < 0 ? -1 : std::max(0, int(count) - 1);
    s.playerLoops = end == 0 ? s.repeats : 0; s.player.numberOfLoops = s.playerLoops;
    if (s.player.playing) s.startLoopTimer(); return 0;
}
SQInteger volume(HSQUIRRELVM vm) {
    args(vm, 3); auto value = number(vm, 2), duration = optNumber(vm, 3, 0), tempo = optNumber(vm, 4, 0);
    if (value < 0 || value > 1) throw std::runtime_error("Sound volume outside 0...1");
    auto &s = sound(vm);
    s.volume.set(value, duration, tempo); s.applyVolume();
    return 0;
}
SQInteger setType(HSQUIRRELVM vm) {
    args(vm, 1); auto value = number(vm, 2);
    if (value != floor(value) || value < 0 || value > 5) throw std::runtime_error("Unsupported sound type");
    sound(vm).type = value; sound(vm).applyVolume(); return 0;
}
SQInteger timeScale(HSQUIRRELVM vm) {
    args(vm, 1); auto value = number(vm, 2);
    if (value < 0) throw std::runtime_error("Negative sound action time scale");
    sound(vm).timeScale = value; return 0;
}
SQInteger getVolume(HSQUIRRELVM vm) { args(vm, 0); sq_pushfloat(vm, sound(vm).volume.value); return 1; }
SQInteger pan(HSQUIRRELVM vm) {
    args(vm, 3); auto value = number(vm, 2);
    if (value < -1 || value > 1) throw std::runtime_error("Sound pan outside -1...1");
    auto &s = sound(vm);
    s.pan.set(value, optNumber(vm, 3, 0), optNumber(vm, 4, 0)); s.player.pan = s.pan.value; return 0;
}
// The title requests normal playback frequency as 0 (= 1.0 default, e.g. MusicStart)
// alongside timed slides. Observed game values go down to 50/1000 = 0.05
// (a1171, a7211, a3124, e11xx), below the AVAudioPlayer 0.5...2.0 rate range,
// so accept a wider range and clamp only the actual playback rate.
SQInteger frequency(HSQUIRRELVM vm) {
    args(vm, 3); auto value = number(vm, 2), duration = optNumber(vm, 3, 0), tempo = optNumber(vm, 4, 0);
    auto &s = sound(vm);
    if (value == 0) value = 1;
    if (!std::isfinite(value) || value < 0 || duration < 0 || duration > 86400000 || tempo != std::floor(tempo) || tempo < 0 || tempo > 60)
        throw std::runtime_error("Negative sound frequency or invalid duration");
    // The scripts slide pitch far outside what a player can do (e352x); keep the value they set and clamp only the playback rate.
    value = std::min(std::max(value, 0.001), 1000.0);
    s.frequency.set(value, duration, tempo);
    if (s.player) { s.player.enableRate = YES; s.player.rate = clampRate(s.frequency.value); }
    return 0;
}
SQInteger getFrequency(HSQUIRRELVM vm) { args(vm, 0); sq_pushfloat(vm, sound(vm).frequency.value); return 1; }
SQInteger seek(HSQUIRRELVM vm) {
    args(vm, 1);
    SQInteger value;
    if (sq_gettype(vm, 2) != OT_INTEGER || SQ_FAILED(sq_getinteger(vm, 2, &value))) throw std::runtime_error("Sound seek expects one integer position");
    auto &s = loaded(vm);
    // Restoring a save replays the stored position, which can be negative (unset) or past the end; clamp to the stream.
    s.startAt = std::max(0.0, std::min<double>(value / 1000.0, s.duration));
    s.player.currentTime = s.startAt;
    return 0;
}
SQInteger setEcho(HSQUIRRELVM vm) {
    args(vm, 5);
    auto &s = sound(vm);
    s.echoMix = number(vm, 2); s.echoFeedback = number(vm, 3);
    s.echoLeftDelay = number(vm, 4); s.echoRightDelay = number(vm, 5);
    if (sq_gettype(vm, 6) != OT_INTEGER || SQ_FAILED(sq_getinteger(vm, 6, &s.echoPanDelay)))
        throw std::runtime_error("Sound echo pan delay must be an integer");
    return 0;
}
SQInteger setPresetReverb(HSQUIRRELVM vm) {
    args(vm, 1);
    auto &s = sound(vm);
    if (sq_gettype(vm, 2) != OT_INTEGER || SQ_FAILED(sq_getinteger(vm, 2, &s.reverbType)))
        throw std::runtime_error("Sound reverb type must be an integer");
    return 0;
}
SQInteger setVolumeControlFadeTime(HSQUIRRELVM vm) {
    args(vm, 4);
    auto &s = sound(vm);
    s.fadeInTime = number(vm, 2);
    if (sq_gettype(vm, 3) != OT_INTEGER || SQ_FAILED(sq_getinteger(vm, 3, &s.fadeInTempo)))
        throw std::runtime_error("Sound fade-in tempo must be an integer");
    s.fadeOutTime = number(vm, 4);
    if (sq_gettype(vm, 5) != OT_INTEGER || SQ_FAILED(sq_getinteger(vm, 5, &s.fadeOutTempo)))
        throw std::runtime_error("Sound fade-out tempo must be an integer");
    if (s.fadeInTime < 0 || s.fadeOutTime < 0) throw std::runtime_error("Negative sound control fade time");
    return 0;
}
template<SoundAction Sound::*action> SQInteger setActionTimer(HSQUIRRELVM vm) {
    args(vm, 1); auto &s = sound(vm); (s.*action).setElapsed(number(vm, 2));
    if (action == &Sound::volume) s.applyVolume();
    else if (action == &Sound::pan) { if (s.player) s.player.pan = (s.*action).value; }
    else if (s.player) s.player.rate = clampRate((s.*action).value);
    return 0;
}
template<SoundAction Sound::*action> SQInteger getActionTimer(HSQUIRRELVM vm) {
    args(vm, 0); sq_pushinteger(vm, (SQInteger)(sound(vm).*action).elapsed); return 1;
}
SQInteger getAmplitude(HSQUIRRELVM vm) { args(vm, 0); sound(vm); sq_pushfloat(vm, 0); return 1; }
SQInteger getPulse(HSQUIRRELVM vm) { args(vm, 0); sound(vm); sq_pushinteger(vm, 0); return 1; }

SQInteger addGroup(HSQUIRRELVM vm) {
    args(vm,3); std::string name=text(vm,2);
    auto priority=number(vm,3), attenuation=number(vm,4);
    if(name.empty()||name.size()>256||!std::isfinite(priority)||!std::isfinite(attenuation)||attenuation<0||attenuation>1000)
        throw std::runtime_error("Invalid sound group, priority or attenuation");
    auto &s=sound(vm);if(s.groups.size()>=128&&!s.groups.count(name))throw std::runtime_error("Sound group limit reached");
    // ponytail: priority/attenuation recorded by the scripts; cross-group ducking is not mixed yet.
    s.groups.insert(name);s.applyVolume();return 0;
}
SQInteger getPan(HSQUIRRELVM vm) { args(vm, 0); sq_pushfloat(vm, sound(vm).pan.value); return 1; }
template<int mode> SQInteger time(HSQUIRRELVM vm) {
    args(vm, 0); auto &s = loaded(vm); double at = s.player ? s.player.currentTime : s.startAt;
    sq_pushinteger(vm, (mode == 0 ? at : mode == 1 ? s.duration - at : s.duration) * 1000); return 1;
}
template<SQFUNCTION function> SQInteger checked(HSQUIRRELVM vm) {
    try { return function(vm); } catch (const std::exception &error) { return sq_throwerror(vm, error.what()); }
}
}
void tn_update_sound_group(HSQUIRRELVM vm, const char *group, double volume) {
    tn_group_volumes(vm)[group]=volume;
    for(auto pointer:tn_sounds(vm))static_cast<Sound *>(pointer)->applyVolume();
}
void tn_update_sound_type(HSQUIRRELVM vm, int type, double volume) {
    tn_type_volumes(vm)[type]=volume;
    for(auto pointer:tn_sounds(vm))static_cast<Sound *>(pointer)->applyVolume();
}
void tn_describe_sounds(HSQUIRRELVM vm, std::string &out) {
    char line[256]; int index = 0;
    for (auto pointer : tn_sounds(vm)) {
        auto &s = *static_cast<Sound *>(pointer);
        snprintf(line, sizeof(line), "sound %d [%s] type=%d decoded=%d playing=%d seconds=%.1f volume=%.2f\n", index++, s.name.c_str(), s.type,
            s.player ? 1 : 0, s.player.playing ? 1 : 0, s.duration, s.volume.value);
        out += line;
    }
}
void tn_advance_sounds(HSQUIRRELVM vm, double seconds) {
    for (auto pointer : tn_sounds(vm)) {
        auto &s = *static_cast<Sound *>(pointer);
        // ponytail: frame-rate property steps; use PCM ramps if audible stepping occurs.
        double milliseconds = seconds * 1000 * s.timeScale;
        if (s.volume.advance(milliseconds)) {
            s.applyVolume();
            if (s.volume.target == 0 && s.volume.elapsed >= s.volume.duration) {
                halt(s);
            }
        }
        if (s.pan.advance(milliseconds)) s.player.pan = s.pan.value;
        if (s.frequency.advance(milliseconds) && s.player) s.player.rate = clampRate(s.frequency.value);
    }
}
void tn_register_sound(HSQUIRRELVM vm) {
    sq_pushroottable(vm); sq_pushstring(vm, "SQSound", -1); sq_newclass(vm, SQFalse); sq_settypetag(vm, -1, &soundTag);
    struct Method { const char *name; SQFUNCTION function; };
    const Method methods[] = {{"constructor", checked<construct>}, {"create", checked<load>}, {"load", checked<load>}, {"play", checked<play>}, {"stop", checked<stop>}, {"pause", checked<pause>}, {"onResume", checked<resume>}, {"isPlaying", checked<playing>}, {"isPaused", checked<paused>}, {"addSoundGroup", checked<addGroup>}, {"setType", checked<setType>}, {"setTimeScale", checked<timeScale>}, {"setLoop", checked<loop>}, {"setVolume", checked<volume>}, {"getVolume", checked<getVolume>}, {"setFrequency", checked<frequency>}, {"getFrequency", checked<getFrequency>}, {"setPan", checked<pan>}, {"getPan", checked<getPan>}, {"seek", checked<seek>}, {"setEcho", checked<setEcho>}, {"setPresetReverb", checked<setPresetReverb>}, {"setVolumeControlFadeTime", checked<setVolumeControlFadeTime>}, {"setVolumeTimer", checked<setActionTimer<&Sound::volume>>}, {"getVolumeTimer", checked<getActionTimer<&Sound::volume>>}, {"setPanTimer", checked<setActionTimer<&Sound::pan>>}, {"getPanTimer", checked<getActionTimer<&Sound::pan>>}, {"setFrequencyTimer", checked<setActionTimer<&Sound::frequency>>}, {"getFrequencyTimer", checked<getActionTimer<&Sound::frequency>>}, {"getAmplitude", checked<getAmplitude>}, {"getPulse", checked<getPulse>}, {"getDurationTime", checked<time<0>>}, {"getRemainTime", checked<time<1>>}, {"getTotalTime", checked<time<2>>}};
    for (auto method : methods) { sq_pushstring(vm, method.name, -1); sq_newclosure(vm, method.function, 0); sq_newslot(vm, -3, SQFalse); }
    sq_newslot(vm, -3, SQFalse); sq_pop(vm, 1);
}
