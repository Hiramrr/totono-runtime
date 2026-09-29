#import <AVFoundation/AVFoundation.h>
#include <squirrel.h>
#include <vector>
#include <string>
#include <stdexcept>
#include <cmath>
#include <map>
#include <set>
#include <algorithm>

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
AVAudioPlayer *player(HSQUIRRELVM vm) { auto p = sound(vm).player; if (!p) throw std::runtime_error("SQSound is not loaded"); return p; }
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
    auto s=new Sound;s->registry=&registry;s->groupVolumes=&tn_group_volumes(vm);s->typeVolumes=&tn_type_volumes(vm);registry.push_back(s);
    sq_setinstanceup(vm, 1, s); sq_setreleasehook(vm, 1, release); return 0;
}
SQInteger load(HSQUIRRELVM vm) {
    args(vm, 1); auto &s = sound(vm); auto bytes = tn_load_resource(vm, text(vm, 2));
    @autoreleasepool {
        NSError *error = nil;
        NSData *data = [NSData dataWithBytes:bytes.data() length:bytes.size()];
        // ponytail: AVAudioPlayer parses Ogg headers but play returns NO; decode via AVAudioFile to PCM-backed WAV once at load.
        if (bytes.size() >= 4 && bytes[0] == 'O' && bytes[1] == 'g' && bytes[2] == 'g' && bytes[3] == 'S') {
            NSString *tmp = [[NSTemporaryDirectory() stringByAppendingPathComponent:[[NSUUID UUID] UUIDString]] stringByAppendingPathExtension:@"ogg"];
            if (![data writeToFile:tmp atomically:YES]) throw std::runtime_error("Cannot stage Ogg for decode");
            @try {
                AVAudioFile *file = [[AVAudioFile alloc] initForReading:[NSURL fileURLWithPath:tmp] error:&error];
                if (!file) throw std::runtime_error(error ? [[error localizedDescription] UTF8String] : "Ogg open failed");
                if (file.length <= 0 || file.length > 64 * 1024 * 1024) throw std::runtime_error("Ogg frame count out of range");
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
                data = wav;
            } @finally {
                [[NSFileManager defaultManager] removeItemAtPath:tmp error:nil];
            }
            error = nil;
        }
        AVAudioPlayer *p = [[AVAudioPlayer alloc] initWithData:data error:&error];
        if (!p) throw std::runtime_error(error ? [[error localizedDescription] UTF8String] : "Audio decoding failed");
        p.enableRate = YES; p.rate = clampRate(s.frequency.value);
        [s.player stop]; s.player = p; s.paused = false; [s.loopTimer invalidate]; s.loopTimer = nil; s.loopStart = 0; s.loopEnd = 0; s.loopCount = 1; s.repeats = 0; s.applyVolume(); s.player.pan = s.pan.value;
    }
    sq_pushinteger(vm, 0); return 1;
}
SQInteger play(HSQUIRRELVM vm) {
    args(vm, 0); auto &s = sound(vm); auto p = player(vm);
    if (!s.paused) s.repeats = s.loopCount < 0 ? -1 : std::max(0, s.loopCount - 1);
    if (![p play]) throw std::runtime_error("Audio playback failed");
    s.paused = false; s.startLoopTimer(); return 0;
}
SQInteger stop(HSQUIRRELVM vm) { args(vm, 0); auto p = player(vm); [p stop]; p.currentTime = 0; sound(vm).paused = false; [sound(vm).loopTimer invalidate]; sound(vm).loopTimer = nil; return 0; }
SQInteger pause(HSQUIRRELVM vm) { args(vm, 0); auto p = player(vm); if (p.playing) { [p pause]; sound(vm).paused = true; } return 0; }
SQInteger resume(HSQUIRRELVM vm) { args(vm, 0); if (sound(vm).paused) return play(vm); return 0; }
SQInteger playing(HSQUIRRELVM vm) { args(vm, 0); sq_pushbool(vm, sound(vm).player.playing); return 1; }
SQInteger paused(HSQUIRRELVM vm) { args(vm, 0); sq_pushbool(vm, sound(vm).paused); return 1; }
SQInteger loop(HSQUIRRELVM vm) {
    args(vm, 3); auto count = number(vm, 2), start = number(vm, 3), end = number(vm, 4);
    auto p = player(vm); auto &s = sound(vm);
    if (count != floor(count) || count < -1 || count > 100000 || start < 0 || end < 0 ||
        ((start != 0 || end != 0) && (end <= start || end > p.duration * 1000))) throw std::runtime_error("Invalid sound loop range or count");
    s.loopStart = start / 1000; s.loopEnd = end / 1000; s.loopCount = count;
    s.repeats = count < 0 ? -1 : std::max(0, int(count) - 1);
    p.numberOfLoops = end == 0 ? s.repeats : 0;
    if (p.playing) s.startLoopTimer(); return 0;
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
    if (!std::isfinite(value) || value < 0.01 || value > 8.0 || duration < 0 || duration > 86400000 || tempo != std::floor(tempo) || tempo < 0 || tempo > 60)
        throw std::runtime_error("Sound frequency outside 0.01...8.0 or invalid duration");
    s.frequency.set(value, duration, tempo);
    if (s.player) { s.player.enableRate = YES; s.player.rate = clampRate(s.frequency.value); }
    return 0;
}
SQInteger getFrequency(HSQUIRRELVM vm) { args(vm, 0); sq_pushfloat(vm, sound(vm).frequency.value); return 1; }
SQInteger seek(HSQUIRRELVM vm) {
    args(vm, 1);
    SQInteger value;
    if (sq_gettype(vm, 2) != OT_INTEGER || SQ_FAILED(sq_getinteger(vm, 2, &value))) throw std::runtime_error("Sound seek expects one integer position");
    auto p = player(vm);
    // Restoring a save replays the stored position, which can be negative (unset) or past the end; clamp to the stream.
    p.currentTime = std::max(0.0, std::min<double>(value / 1000.0, p.duration));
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
    args(vm, 0); auto p = player(vm);
    sq_pushinteger(vm, (mode == 0 ? p.currentTime : mode == 1 ? p.duration - p.currentTime : p.duration) * 1000); return 1;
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
void tn_advance_sounds(HSQUIRRELVM vm, double seconds) {
    for (auto pointer : tn_sounds(vm)) {
        auto &s = *static_cast<Sound *>(pointer);
        // ponytail: frame-rate property steps; use PCM ramps if audible stepping occurs.
        double milliseconds = seconds * 1000 * s.timeScale;
        if (s.volume.advance(milliseconds)) {
            s.applyVolume();
            if (s.volume.target == 0 && s.volume.elapsed >= s.volume.duration) {
                [s.player stop]; s.player.currentTime = 0; s.paused = false;
                [s.loopTimer invalidate]; s.loopTimer = nil;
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
