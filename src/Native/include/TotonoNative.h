#ifndef TOTONO_NATIVE_H
#define TOTONO_NATIVE_H
#include <stddef.h>
#include <stdint.h>
#include <CoreGraphics/CoreGraphics.h>
#ifdef __cplusplus
extern "C" {
#endif
int tn_aes(const uint8_t *data, size_t size, const uint8_t *key, const uint8_t *iv, uint8_t *out, size_t *out_size, int encrypt);
int tn_zstd(const uint8_t *data, size_t size, uint8_t *out, size_t out_size);
size_t tn_zstd_compress_bound(size_t size);
size_t tn_zstd_compress(const uint8_t *data, size_t size, uint8_t *out, size_t out_size);
uint8_t *tn_mwcf_decode(const uint8_t *data, size_t size, size_t *out_size, char *error, size_t capacity);
char *tn_snapshot_summary(const uint8_t *data, size_t size, char *error, size_t capacity);
char *tn_snapshot_tail_summary(const uint8_t *data, size_t size, char *error, size_t capacity);
char *tn_frames_summary(const uint8_t *data, size_t size, char *error, size_t capacity);
char *tn_writesavedata_validate(const uint8_t *data, size_t size, char *error, size_t capacity);
int tn_graph_codec_selfcheck(void);
void tn_sha256(const uint8_t *data, size_t size, uint8_t *out);
// Host access is limited to verified resource callbacks and the configured save directory.
typedef uint8_t *(*TNLoadScript)(void *context, const char *path, size_t *size, char *error, size_t capacity);
uint8_t *tn_compile(const uint8_t *data, size_t size, size_t *compiled_size, char *error, size_t capacity);
void tn_free(void *pointer);
typedef struct TNSession TNSession;
TNSession *tn_session_open(const uint8_t *data, size_t size, int width, int height, TNLoadScript loader, void *context, char *error, size_t capacity);
// 0 finished, 1 failed, 2 suspended. Use and destroy on the creating thread.
int tn_session_step(TNSession *session, char *error, size_t capacity);
int tn_session_eval_probe(TNSession *session, const char *source, char *error, size_t capacity);
void tn_session_add_font(TNSession *session, const char *face, const char *path);
void tn_session_set_resource_loader(TNSession *session, TNLoadScript loader);
void tn_session_frame_time(TNSession *session, double seconds);
int tn_session_request_close(TNSession *session, char *error, size_t capacity);
int tn_session_sprite_count(TNSession *session);
void tn_session_key(TNSession *session, int key, int down);
void tn_session_mouse(TNSession *session, double x, double y);
CGImageRef tn_session_render(TNSession *session, int width, int height, char *error, size_t capacity) CF_RETURNS_RETAINED;
const char *tn_session_window_title(TNSession *session);
const char *tn_session_save_error(TNSession *session);
const char *tn_session_dump(TNSession *session);
void tn_session_set_save_root(TNSession *session, const char *path);
void tn_session_close(TNSession *session);
int tn_squirrel(const uint8_t *data, size_t size, int execute, int width, int height, TNLoadScript loader, void *context, char *error, size_t capacity);
#ifdef __cplusplus
}
// Shared MWCF container decode (also used by SQFile reads). Declared here
// so the Swift-imported C surface stays clean.
#include <vector>
std::vector<unsigned char> tn_decode_mwcf_shared(const uint8_t *data, size_t size);
#endif
#endif
