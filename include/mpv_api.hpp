#pragma once
/**
 * @file mpv_api.hpp
 * @brief A libmpv nyilvános felületének (client.h, render.h, render_gl.h; ISC licenc) az a része, amit a videó használ,
 *        futás közben betöltve (dlopen; Windowson windows/gui/video_mpv_load.hpp). Így a program a könyvtár nélkül is
 *        fordul és elindul; ha hiányzik, a videó helyén az látszik, hogy mi kell hozzá.
 *
 * A számértékek a 2-es főverzió (libmpv.so.2) állandó felületei; más főverziót nem töltünk be.
 */
#ifndef _WIN32
#include <dlfcn.h>
#endif

#include <cstdint>
#include <string>
#include <type_traits>

namespace aq_mpv {

struct Handle;
struct RenderContext;

enum Format { kString = 1, kFlag = 3, kInt64 = 4, kDouble = 5, kNodeMap = 8 };
enum EventId { kNone = 0, kShutdown = 1, kGetPropertyReply = 3, kCommandReply = 5, kStartFile = 6, kEndFile = 7, kFileLoaded = 8, kPlaybackRestart = 21, kPropertyChange = 22, kHook = 25 };
enum EndReason { kEof = 0, kStop = 2, kQuit = 3, kError = 4 };
enum Error { kLoadingFailed = -13, kNothingToPlay = -16, kUnknownFormat = -17 };
enum RenderParamType { kInvalid = 0, kApiType = 1, kGlInit = 2, kGlFbo = 3, kFlipY = 4, kX11Display = 8, kWlDisplay = 9,
                       kBlockForTargetTime = 12, kSkipRendering = 13, kD3d11Init = 21, kD3d11Fbo = 22 };   // a két utolsó 0.42.0-tól
inline constexpr uint64_t kUpdateFrame = 1;

struct EventProperty { const char* name; int format; void* data; };
struct EventStartFile { int64_t entryId; };
struct EventEndFile { int reason; int error; int64_t entryId; int64_t insertId; int insertCount; };
struct NodeList;
struct Node { union { char* string; int flag; int64_t int64; double number; NodeList* list; } u; int format; };
struct NodeList { int num; Node* values; char** keys; };
struct EventCommand { Node result; };
struct EventHook { const char* name; uint64_t id; };
struct Event { int id; int error; uint64_t userdata; void* data; };
struct RenderParam { int type; void* data; };
struct GlInit { void* (*getProc)(void* ctx, const char* name); void* ctx; };
struct GlFbo { int fbo, w, h, internalFormat; };
struct D3d11Init { void* device; };   // ID3D11Device*
struct D3d11Fbo { void* tex; };       // ID3D11Texture2D*

struct Api {
    unsigned long (*client_api_version)() = nullptr;
    const char* (*error_string)(int) = nullptr;
    void (*free)(void*) = nullptr;
    Handle* (*create)() = nullptr;
    int (*initialize)(Handle*) = nullptr;
    void (*terminate_destroy)(Handle*) = nullptr;
    int (*set_option_string)(Handle*, const char*, const char*) = nullptr;
    int (*command)(Handle*, const char**) = nullptr;
    int (*command_async)(Handle*, uint64_t, const char**) = nullptr;
    int (*set_property_string)(Handle*, const char*, const char*) = nullptr;
    char* (*get_property_string)(Handle*, const char*) = nullptr;
    int (*get_property_async)(Handle*, uint64_t, const char*, int) = nullptr;
    int (*observe_property)(Handle*, uint64_t, const char*, int) = nullptr;
    Event* (*wait_event)(Handle*, double) = nullptr;
    int (*hook_add)(Handle*, uint64_t, const char*, int) = nullptr;
    int (*hook_continue)(Handle*, uint64_t) = nullptr;
    void (*set_wakeup_callback)(Handle*, void (*)(void*), void*) = nullptr;
    int (*render_context_create)(RenderContext**, Handle*, RenderParam*) = nullptr;
    void (*render_context_set_update_callback)(RenderContext*, void (*)(void*), void*) = nullptr;
    uint64_t (*render_context_update)(RenderContext*) = nullptr;
    int (*render_context_render)(RenderContext*, RenderParam*) = nullptr;
    void (*render_context_free)(RenderContext*) = nullptr;

#ifndef _WIN32
    /** false: nincs a gépen (vagy hiányos) libmpv; az ok az err-ben. */
    bool load(std::string& err) {
        void* so = dlopen("libmpv.so.2", RTLD_NOW | RTLD_LOCAL);
        if (!so) {
            const char* e = dlerror();
            err = e ? e : "libmpv.so.2";
            return false;
        }
        return bind([so](const char* name) { return dlsym(so, name); }, err);   // a könyvtár a program végéig betöltve marad
    }
#endif

    /** A függvények felvétele a betöltött könyvtárból (sym: név -> cím); false: valamelyik hiányzik, a neve az err-ben. */
    template <class Sym>
    bool bind(Sym&& sym, std::string& err) {
        err.clear();
        const auto get = [&](auto& fn, const char* name) {
            fn = reinterpret_cast<std::remove_reference_t<decltype(fn)>>(sym(name));
            if (!fn && err.empty()) err = name;
        };
        get(client_api_version, "mpv_client_api_version");
        get(error_string, "mpv_error_string");
        get(free, "mpv_free");
        get(create, "mpv_create");
        get(initialize, "mpv_initialize");
        get(terminate_destroy, "mpv_terminate_destroy");
        get(set_option_string, "mpv_set_option_string");
        get(command, "mpv_command");
        get(command_async, "mpv_command_async");
        get(set_property_string, "mpv_set_property_string");
        get(get_property_string, "mpv_get_property_string");
        get(get_property_async, "mpv_get_property_async");
        get(observe_property, "mpv_observe_property");
        get(wait_event, "mpv_wait_event");
        get(hook_add, "mpv_hook_add");
        get(hook_continue, "mpv_hook_continue");
        get(set_wakeup_callback, "mpv_set_wakeup_callback");
        get(render_context_create, "mpv_render_context_create");
        get(render_context_set_update_callback, "mpv_render_context_set_update_callback");
        get(render_context_update, "mpv_render_context_update");
        get(render_context_render, "mpv_render_context_render");
        get(render_context_free, "mpv_render_context_free");
        return err.empty();
    }
};

} // namespace aq_mpv
