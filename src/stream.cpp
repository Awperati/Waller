// Shares pictures with the Plasma desktop through PipeWire. Pictures stay on the
// graphics card whenever the desktop runs on the same one.
#include <pipewire/pipewire.h>
#include <spa/param/video/format-utils.h>
#include <spa/pod/builder.h>
#include <sys/mman.h>
#include <unistd.h>
#include <algorithm>
#include "output.h"
#ifndef SPA_DATA_FLAG_MAPPABLE
#define SPA_DATA_FLAG_MAPPABLE (1u << 3)  // missing before PipeWire 0.3.66
#endif

struct StreamOutput : Output {
  pw_thread_loop* loop = nullptr; pw_context* ctx = nullptr; pw_core* core = nullptr; pw_stream* st = nullptr; spa_hook hook{}; int fps = 60; uint64_t modifier = 0; bool canDma = false, streaming = false, dma = false; uint32_t node = 0; int planes = 1; std::string name;
  struct Buf { GLuint tex = 0, fbo = 0; int fds[4] = {-1, -1, -1, -1}; EGLint stride[4] = {}, off[4] = {}; void* map = nullptr; size_t size = 0; }; Fbo shm; GLuint pbo[2] = {0, 0}; int pboIdx = 0; uint64_t shots = 0;
  std::vector<Buf*> dead, pool;  // made and freed on the drawing thread only; PipeWire borrows from the pool
  bool exportTex(Buf& b) {
    glCreateTextures(GL_TEXTURE_2D, 1, &b.tex); glTextureStorage2D(b.tex, 1, GL_RGBA8, w, h); glCreateFramebuffers(1, &b.fbo); glNamedFramebufferTexture(b.fbo, GL_COLOR_ATTACHMENT0, b.tex, 0); glFlush();
    EGLImage im = eglCreateImage(egl.dpy, egl.ctx, EGL_GL_TEXTURE_2D, (EGLClientBuffer)(uintptr_t)b.tex, nullptr); if (im == EGL_NO_IMAGE) return false; int cc = 0; EGLuint64KHR mod = 0; bool ok = eglExportDMABUFImageQueryMESA(egl.dpy, im, &cc, &planes, &mod) && planes <= 4 && eglExportDMABUFImageMESA(egl.dpy, im, b.fds, b.stride, b.off); eglDestroyImage(egl.dpy, im); modifier = mod; for (int i = 1; i < planes; i++) if (b.fds[i] < 0) b.fds[i] = dup(b.fds[0]); return ok && b.fds[0] >= 0;
  }
  static void freeBuf(Buf* b) { if (b->tex) glDeleteTextures(1, &b->tex); if (b->fbo) glDeleteFramebuffers(1, &b->fbo); for (int f : b->fds) if (f >= 0) close(f); if (b->map) munmap(b->map, b->size); delete b; }
  const spa_pod* format(spa_pod_builder* b, spa_video_format f, bool mod) {
    spa_pod_frame fr; spa_pod_builder_push_object(b, &fr, SPA_TYPE_OBJECT_Format, SPA_PARAM_EnumFormat); spa_pod_builder_add(b, SPA_FORMAT_mediaType, SPA_POD_Id(SPA_MEDIA_TYPE_video), SPA_FORMAT_mediaSubtype, SPA_POD_Id(SPA_MEDIA_SUBTYPE_raw), SPA_FORMAT_VIDEO_format, SPA_POD_Id(f), 0);
    if (mod) { spa_pod_builder_prop(b, SPA_FORMAT_VIDEO_modifier, SPA_POD_PROP_FLAG_MANDATORY); spa_pod_builder_long(b, (int64_t)modifier); }
    spa_rectangle sz{(uint32_t)w, (uint32_t)h}; spa_fraction zero{0, 1}, mx{(uint32_t)std::max(fps, 240), 1}, one{0, 1}; spa_pod_builder_add(b, SPA_FORMAT_VIDEO_size, SPA_POD_Rectangle(&sz), SPA_FORMAT_VIDEO_framerate, SPA_POD_Fraction(&zero), SPA_FORMAT_VIDEO_maxFramerate, SPA_POD_CHOICE_RANGE_Fraction(&mx, &one, &mx), 0); return (const spa_pod*)spa_pod_builder_pop(b, &fr);
  }
  bool init(const std::string& nm, int ww, int hh, int f) {
    name = nm; w = ww; h = hh; fps = f; if (!eglInitOffscreen(egl)) return false; pw_init(nullptr, nullptr);
    if (!getenv("WALLER_NO_DMABUF") && epoxy_has_egl_extension(egl.dpy, "EGL_MESA_image_dma_buf_export")) { canDma = true; for (int i = 0; i < 4 && canDma; i++) { Buf* t = new Buf; canDma = exportTex(*t); pool.push_back(t); } }
    loop = pw_thread_loop_new("waller", nullptr); ctx = pw_context_new(pw_thread_loop_get_loop(loop), nullptr, 0); pw_thread_loop_lock(loop); if (pw_thread_loop_start(loop) < 0) return false; core = pw_context_connect(ctx, nullptr, 0); if (!core) { pw_thread_loop_unlock(loop); ERR("PipeWire is not running"); return false; }
    st = pw_stream_new(core, name.c_str(), pw_properties_new(PW_KEY_MEDIA_CLASS, "Stream/Output/Video", PW_KEY_MEDIA_ROLE, "Screen", PW_KEY_NODE_NAME, name.c_str(), PW_KEY_NODE_DESCRIPTION, "Waller wallpaper", PW_KEY_PRIORITY_SESSION, "1", PW_KEY_NODE_SUSPEND_ON_IDLE, "false", nullptr));
    static const pw_stream_events ev = [] { pw_stream_events e{}; e.version = PW_VERSION_STREAM_EVENTS;
      e.state_changed = [](void* d, pw_stream_state, pw_stream_state n, const char* err) { auto& s = *(StreamOutput*)d; s.streaming = n == PW_STREAM_STATE_STREAMING; DBG("stream is %s", pw_stream_state_as_string(n)); if (n == PW_STREAM_STATE_ERROR) { WARN("stream: %s", err ? err : "failed"); s.closed = true; } if (n >= PW_STREAM_STATE_PAUSED) s.node = pw_stream_get_node_id(s.st); };
      e.param_changed = [](void* d, uint32_t id, const spa_pod* p) { auto& s = *(StreamOutput*)d; if (!p || id != SPA_PARAM_Format) return; s.dma = spa_pod_find_prop(p, nullptr, SPA_FORMAT_VIDEO_modifier) != nullptr; DBG("the desktop takes %s", s.dma ? "graphics memory" : "copies"); uint8_t bf[1024]; spa_pod_builder b = SPA_POD_BUILDER_INIT(bf, sizeof bf); const spa_pod* pr[2];
        pr[0] = (const spa_pod*)spa_pod_builder_add_object(&b, SPA_TYPE_OBJECT_ParamBuffers, SPA_PARAM_Buffers, SPA_PARAM_BUFFERS_buffers, SPA_POD_CHOICE_RANGE_Int(4, 2, 4), SPA_PARAM_BUFFERS_blocks, SPA_POD_Int(s.dma ? s.planes : 1), SPA_PARAM_BUFFERS_size, SPA_POD_Int(s.w * s.h * 4), SPA_PARAM_BUFFERS_stride, SPA_POD_Int(s.w * 4), SPA_PARAM_BUFFERS_dataType, SPA_POD_CHOICE_FLAGS_Int(1 << (s.dma ? SPA_DATA_DmaBuf : SPA_DATA_MemFd)));
        pr[1] = (const spa_pod*)spa_pod_builder_add_object(&b, SPA_TYPE_OBJECT_ParamMeta, SPA_PARAM_Meta, SPA_PARAM_META_type, SPA_POD_Id(SPA_META_Header), SPA_PARAM_META_size, SPA_POD_Int(sizeof(spa_meta_header))); pw_stream_update_params(s.st, pr, 2); };
      e.add_buffer = [](void* d, pw_buffer* pb) { auto& s = *(StreamOutput*)d; spa_data* dt = pb->buffer->datas; Buf* b = nullptr; if (s.dma) { if (s.pool.empty()) return; b = s.pool.back(); s.pool.pop_back(); } else b = new Buf; pb->user_data = b;
        if (s.dma) { for (int i = 0; i < s.planes && i < (int)pb->buffer->n_datas; i++) { dt[i].type = SPA_DATA_DmaBuf; dt[i].flags = SPA_DATA_FLAG_READWRITE; dt[i].fd = b->fds[i]; dt[i].mapoffset = 0; dt[i].maxsize = (uint32_t)(b->stride[i] * s.h); dt[i].data = nullptr; dt[i].chunk->offset = (uint32_t)b->off[i]; dt[i].chunk->stride = b->stride[i]; dt[i].chunk->size = dt[i].maxsize; } }
        else { b->size = (size_t)s.w * s.h * 4; int fd = memfd_create("waller", MFD_CLOEXEC); if (fd < 0 || ftruncate(fd, (off_t)b->size)) return; b->fds[0] = fd; b->map = mmap(nullptr, b->size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0); dt[0].type = SPA_DATA_MemFd; dt[0].flags = SPA_DATA_FLAG_READWRITE | SPA_DATA_FLAG_MAPPABLE; dt[0].fd = fd; dt[0].mapoffset = 0; dt[0].maxsize = (uint32_t)b->size; dt[0].data = b->map; dt[0].chunk->offset = 0; dt[0].chunk->stride = s.w * 4; dt[0].chunk->size = (uint32_t)b->size; } };
      e.remove_buffer = [](void* d, pw_buffer* pb) { auto& s = *(StreamOutput*)d; if (auto* b = (Buf*)pb->user_data) (b->tex ? s.pool : s.dead).push_back(b); pb->user_data = nullptr; }; return e; }();
    pw_stream_add_listener(st, &hook, &ev, this); uint8_t bf[4096]; spa_pod_builder b = SPA_POD_BUILDER_INIT(bf, sizeof bf); std::vector<const spa_pod*> ps; if (canDma) { ps.push_back(format(&b, SPA_VIDEO_FORMAT_RGBx, true)); ps.push_back(format(&b, SPA_VIDEO_FORMAT_RGBA, true)); } ps.push_back(format(&b, SPA_VIDEO_FORMAT_RGBx, false)); ps.push_back(format(&b, SPA_VIDEO_FORMAT_RGBA, false));
    int r = pw_stream_connect(st, PW_DIRECTION_OUTPUT, PW_ID_ANY, (pw_stream_flags)(PW_STREAM_FLAG_DRIVER | PW_STREAM_FLAG_ALLOC_BUFFERS), ps.data(), (uint32_t)ps.size()); pw_thread_loop_unlock(loop); if (r < 0) { ERR("the picture stream could not start"); return false; }
    for (int i = 0; i < 200 && !node; i++) { usleep(10000); } pw_thread_loop_lock(loop); node = pw_stream_get_node_id(st); pw_thread_loop_unlock(loop); return node && node != PW_ID_ANY;
  }
  void dispatch() override { std::vector<Buf*> d; pw_thread_loop_lock(loop); d.swap(dead); pw_thread_loop_unlock(loop); for (auto* b : d) freeBuf(b); }
  uint32_t nodeId() override { return node; }
  bool wants() override { return streaming; }
  void present(const Draw& dr) override {
    pw_thread_loop_lock(loop); pw_buffer* pb = streaming ? pw_stream_dequeue_buffer(st) : nullptr; pw_thread_loop_unlock(loop); if (!pb) return; auto* b = (Buf*)pb->user_data; if (!b) return;
    if (dma) { dr(b->fbo, w, h, false); glFlush(); }
    else {
      shm.create(w, h, GL_RGBA8); dr(shm.fbo, w, h, false); if (!pbo[0]) { glCreateBuffers(2, pbo); for (GLuint p : pbo) glNamedBufferStorage(p, (GLsizeiptr)w * h * 4, nullptr, GL_MAP_READ_BIT | GL_CLIENT_STORAGE_BIT); }
      glBindBuffer(GL_PIXEL_PACK_BUFFER, pbo[pboIdx]); glGetTextureImage(shm.tex, 0, GL_RGBA, GL_UNSIGNED_BYTE, w * h * 4, nullptr); glBindBuffer(GL_PIXEL_PACK_BUFFER, 0); pboIdx ^= 1; int from = shots ? pboIdx : pboIdx ^ 1; if (b->map) if (void* p = glMapNamedBuffer(pbo[from], GL_READ_ONLY)) { memcpy(b->map, p, b->size); glUnmapNamedBuffer(pbo[from]); }
    }
    pw_thread_loop_lock(loop); if (auto* m = (spa_meta_header*)spa_buffer_find_meta_data(pb->buffer, SPA_META_Header, sizeof(spa_meta_header))) { m->pts = (int64_t)(nowSec() * 1e9); m->flags = 0; m->seq = shots; m->dts_offset = 0; } for (uint32_t i = 0; i < pb->buffer->n_datas; i++) { auto& dt = pb->buffer->datas[i]; dt.chunk->flags = SPA_CHUNK_FLAG_NONE; dt.chunk->offset = dma ? (uint32_t)b->off[i] : 0; dt.chunk->stride = dma ? b->stride[i] : w * 4; dt.chunk->size = (uint32_t)(dt.chunk->stride * h); }
    pw_stream_queue_buffer(st, pb); if (pw_stream_is_driving(st)) pw_stream_trigger_process(st); shots++; pw_thread_loop_unlock(loop);
  }
  ~StreamOutput() override { if (loop) { pw_thread_loop_lock(loop); if (st) pw_stream_destroy(st); pw_thread_loop_unlock(loop); pw_thread_loop_stop(loop); for (auto* b : dead) freeBuf(b); for (auto* b : pool) freeBuf(b); if (core) pw_core_disconnect(core); if (ctx) pw_context_destroy(ctx); pw_thread_loop_destroy(loop); } }
};
std::unique_ptr<Output> makeStream(const std::string& n, int w, int h, int fps) { auto r = std::make_unique<StreamOutput>(); if (!r->init(n, w, h, fps)) return nullptr; return r; }
