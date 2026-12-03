#import <AVFoundation/AVFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <algorithm>
#include <cmath>
#include <cstdlib>

// Movie sprites. The game ships WMV3/VC-1 with WMA audio, which AVFoundation cannot read, so the host
// converts each movie once (see MovieCache.swift) and this file plays the converted H.264 video and AAC audio.
namespace {
struct Movie {
    NSURL *video = nil;
    AVAssetReader *reader = nil;
    AVAssetReaderTrackOutput *output = nil;
    AVAudioPlayer *audio = nil;
    CMSampleBufferRef pending = nullptr;
    double width = 0, height = 0, duration = 0, time = 0, volume = 1;
    bool playing = false, paused = false, loop = false, silent = false;
    ~Movie() { if (pending) CFRelease(pending); [reader cancelReading]; [audio stop]; }
};

// Starts decoding at `seconds`; frames come out in presentation order from there.
bool startReader(Movie &movie, double seconds) {
    if (movie.pending) { CFRelease(movie.pending); movie.pending = nullptr; }
    [movie.reader cancelReading]; movie.reader = nil; movie.output = nil;
    AVURLAsset *asset = [AVURLAsset URLAssetWithURL:movie.video options:nil];
    AVAssetTrack *track = [[asset tracksWithMediaType:AVMediaTypeVideo] firstObject];
    if (!track) return false;
    NSError *error = nil;
    AVAssetReader *reader = [[AVAssetReader alloc] initWithAsset:asset error:&error];
    if (!reader) return false;
    AVAssetReaderTrackOutput *output = [[AVAssetReaderTrackOutput alloc] initWithTrack:track
        outputSettings:@{(id)kCVPixelBufferPixelFormatTypeKey: @(kCVPixelFormatType_32BGRA)}];
    output.alwaysCopiesSampleData = NO;
    if (![reader canAddOutput:output]) return false;
    [reader addOutput:output];
    if (seconds > 0) reader.timeRange = CMTimeRangeMake(CMTimeMakeWithSeconds(seconds, 600), kCMTimePositiveInfinity);
    if (![reader startReading]) return false;
    movie.reader = reader; movie.output = output;
    movie.pending = [output copyNextSampleBuffer];
    return true;
}

CGImageRef copyImage(CMSampleBufferRef sample) {
    CVImageBufferRef pixels = CMSampleBufferGetImageBuffer(sample);
    if (!pixels || CVPixelBufferLockBaseAddress(pixels, kCVPixelBufferLock_ReadOnly) != kCVReturnSuccess) return nullptr;
    size_t width = CVPixelBufferGetWidth(pixels), height = CVPixelBufferGetHeight(pixels), stride = CVPixelBufferGetBytesPerRow(pixels);
    CFDataRef data = CFDataCreate(nullptr, (const UInt8 *)CVPixelBufferGetBaseAddress(pixels), stride * height);
    CVPixelBufferUnlockBaseAddress(pixels, kCVPixelBufferLock_ReadOnly);
    if (!data) return nullptr;
    CGDataProviderRef provider = CGDataProviderCreateWithCFData(data); CFRelease(data);
    CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CGImageRef image = CGImageCreate(width, height, 8, 32, stride, space, kCGBitmapByteOrder32Little | (CGBitmapInfo)kCGImageAlphaNoneSkipFirst,
                                     provider, nullptr, true, kCGRenderingIntentDefault);
    CGColorSpaceRelease(space); CGDataProviderRelease(provider);
    return image;
}
}

// Returns null when the converted movie is missing or unreadable; the sprite then behaves as an empty movie.
void *tn_movie_open(const char *videoPath, const char *audioPath, double *width, double *height, double *duration) {
    @autoreleasepool {
        NSString *path = [NSString stringWithUTF8String:videoPath];
        if (!path || ![[NSFileManager defaultManager] fileExistsAtPath:path]) return nullptr;
        auto *movie = new Movie;
        movie->video = [NSURL fileURLWithPath:path];
        movie->silent = getenv("TOTONO_SILENT") != nullptr;
        AVURLAsset *asset = [AVURLAsset URLAssetWithURL:movie->video options:nil];
        AVAssetTrack *track = [[asset tracksWithMediaType:AVMediaTypeVideo] firstObject];
        double seconds = CMTimeGetSeconds(asset.duration);
        if (!track || !std::isfinite(seconds) || seconds <= 0 || !startReader(*movie, 0)) { delete movie; return nullptr; }
        movie->width = track.naturalSize.width; movie->height = track.naturalSize.height; movie->duration = seconds;
        NSString *sound = audioPath ? [NSString stringWithUTF8String:audioPath] : nil;
        if (sound && !movie->silent && [[NSFileManager defaultManager] fileExistsAtPath:sound]) {
            movie->audio = [[AVAudioPlayer alloc] initWithContentsOfURL:[NSURL fileURLWithPath:sound] error:nil];
            [movie->audio prepareToPlay];
        }
        *width = movie->width; *height = movie->height; *duration = seconds;
        return movie;
    }
}
void tn_movie_close(void *handle) { @autoreleasepool { delete static_cast<Movie *>(handle); } }
void tn_movie_play(void *handle, bool loop) {
    auto &movie = *static_cast<Movie *>(handle);
    movie.loop = loop;
    if (!movie.paused && (movie.time >= movie.duration || !movie.pending)) { movie.time = 0; startReader(movie, 0); movie.audio.currentTime = 0; }
    movie.playing = true; movie.paused = false;
    movie.audio.volume = movie.volume; [movie.audio play];
}
void tn_movie_pause(void *handle) {
    auto &movie = *static_cast<Movie *>(handle);
    if (movie.playing) { movie.playing = false; movie.paused = true; [movie.audio pause]; }
}
void tn_movie_stop(void *handle) {
    auto &movie = *static_cast<Movie *>(handle);
    movie.playing = false; movie.paused = false; [movie.audio stop];
}
void tn_movie_seek(void *handle, double seconds) {
    @autoreleasepool {
        auto &movie = *static_cast<Movie *>(handle);
        movie.time = std::max(0.0, std::min(seconds, movie.duration));
        startReader(movie, movie.time); movie.audio.currentTime = movie.time;
    }
}
void tn_movie_set_loop(void *handle, bool loop) { static_cast<Movie *>(handle)->loop = loop; }
void tn_movie_set_volume(void *handle, double volume) {
    auto &movie = *static_cast<Movie *>(handle);
    movie.volume = volume; movie.audio.volume = volume;
}
bool tn_movie_playing(void *handle) { return static_cast<Movie *>(handle)->playing; }
bool tn_movie_paused(void *handle) { return static_cast<Movie *>(handle)->paused; }
double tn_movie_time(void *handle) { return static_cast<Movie *>(handle)->time; }
double tn_movie_duration(void *handle) { return static_cast<Movie *>(handle)->duration; }

// Advances the movie clock and returns the frame to show now (retained), or null when it has not changed.
CGImageRef tn_movie_advance(void *handle, double seconds) {
    @autoreleasepool {
        auto &movie = *static_cast<Movie *>(handle);
        if (!movie.playing) return nullptr;
        // The soundtrack is the clock while it runs, so picture and sound cannot drift apart.
        if (movie.audio.playing) movie.time = std::max(movie.time, movie.audio.currentTime);
        else movie.time += seconds;
        CMSampleBufferRef latest = nullptr;
        while (movie.pending && CMTimeGetSeconds(CMSampleBufferGetPresentationTimeStamp(movie.pending)) <= movie.time) {
            if (latest) CFRelease(latest);
            latest = movie.pending;
            movie.pending = [movie.output copyNextSampleBuffer];
        }
        CGImageRef image = latest ? copyImage(latest) : nullptr;
        if (latest) CFRelease(latest);
        if (!movie.pending && movie.time >= movie.duration - 0.05) {
            if (movie.loop) { movie.time = 0; startReader(movie, 0); movie.audio.currentTime = 0; if (movie.audio && !movie.audio.playing) [movie.audio play]; }
            else { movie.playing = false; movie.time = movie.duration; [movie.audio stop]; }
        }
        return image;
    }
}
