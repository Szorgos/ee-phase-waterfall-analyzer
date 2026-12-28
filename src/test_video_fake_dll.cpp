/**
 * @file test_video_fake_dll.cpp
 * @brief Próba-DLL a windowsos betöltő tesztjéhez: az utánzott libmpv (test_video_fake_mpv.hpp) a valódi könyvtár
 *        függvényneveivel. AQ_FAKE_MAJOR: a jelentett főverzió. Az Aqulify csomagjába nem kerül.
 */
#include "test_video_fake_mpv.hpp"

#ifndef AQ_FAKE_MAJOR
#define AQ_FAKE_MAJOR 2
#endif
#define AQ_EXPORT extern "C" __declspec(dllexport)

using aq_mpv::Event;
using aq_mpv::Handle;
using aq_mpv::RenderContext;
using aq_mpv::RenderParam;

AQ_EXPORT unsigned long mpv_client_api_version() { return AQ_FAKE_MAJOR * 65536ul + 5; }
AQ_EXPORT const char* mpv_error_string(int e) { return fake::error_string(e); }
AQ_EXPORT void mpv_free(void* p) { fake::freeText(p); }
AQ_EXPORT Handle* mpv_create() { return fake::create(); }
AQ_EXPORT int mpv_initialize(Handle* h) { return fake::initialize(h); }
AQ_EXPORT void mpv_terminate_destroy(Handle* h) { fake::terminate_destroy(h); }
AQ_EXPORT int mpv_set_option_string(Handle* h, const char* k, const char* v) { return fake::set_option_string(h, k, v); }
AQ_EXPORT int mpv_command(Handle* h, const char** a) { return fake::command(h, a); }
AQ_EXPORT int mpv_command_async(Handle* h, uint64_t id, const char** a) { return fake::command_async(h, id, a); }
AQ_EXPORT int mpv_set_property_string(Handle* h, const char* k, const char* v) { return fake::set_property_string(h, k, v); }
AQ_EXPORT char* mpv_get_property_string(Handle* h, const char* k) { return fake::get_property_string(h, k); }
AQ_EXPORT int mpv_get_property_async(Handle* h, uint64_t id, const char* k, int f) { return fake::get_property_async(h, id, k, f); }
AQ_EXPORT int mpv_observe_property(Handle* h, uint64_t id, const char* k, int f) { return fake::observe_property(h, id, k, f); }
AQ_EXPORT Event* mpv_wait_event(Handle* h, double s) { return fake::wait_event(h, s); }
AQ_EXPORT int mpv_hook_add(Handle* h, uint64_t id, const char* n, int p) { return fake::hook_add(h, id, n, p); }
AQ_EXPORT int mpv_hook_continue(Handle* h, uint64_t id) { return fake::hook_continue(h, id); }
AQ_EXPORT void mpv_set_wakeup_callback(Handle* h, void (*fn)(void*), void* c) { fake::set_wakeup_callback(h, fn, c); }
AQ_EXPORT int mpv_render_context_create(RenderContext** r, Handle* h, RenderParam* p) { return fake::render_context_create(r, h, p); }
AQ_EXPORT void mpv_render_context_set_update_callback(RenderContext* r, void (*fn)(void*), void* c) { fake::render_context_set_update_callback(r, fn, c); }
AQ_EXPORT uint64_t mpv_render_context_update(RenderContext* r) { return fake::render_context_update(r); }
AQ_EXPORT int mpv_render_context_render(RenderContext* r, RenderParam* p) { return fake::render_context_render(r, p); }
AQ_EXPORT void mpv_render_context_free(RenderContext* r) { fake::render_context_free(r); }
