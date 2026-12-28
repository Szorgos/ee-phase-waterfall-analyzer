/**
 * @file video_platform_linux.cpp
 * @brief A kis képek linuxos része (lásd video_platform.hpp): GdkPixbuf, a GTK fő szála.
 */
#include "video_platform.hpp"

#include <gdk-pixbuf/gdk-pixbuf.h>
#include <glib.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <memory>

namespace aq_video::platform {

namespace {
std::string jpeg(GdkPixbuf* p) {
    char* buf = nullptr;
    gsize n = 0;
    std::string s;
    if (p && gdk_pixbuf_save_to_buffer(p, &buf, &n, "jpeg", nullptr, "quality", "78", nullptr)) s.assign(buf, n);
    g_free(buf);
    if (p) g_object_unref(p);
    return s;
}
} // namespace

std::filesystem::path thumbDir() { return std::string(g_get_user_cache_dir()) + "/aqulify/video-kepek"; }
bool makePrivateDir(const std::filesystem::path& dir) { return g_mkdir_with_parents(dir.c_str(), 0700) == 0; }

std::string jpegFromRgb(const unsigned char* rgb, int w, int h) {
    return jpeg(gdk_pixbuf_new_from_data(rgb, GDK_COLORSPACE_RGB, FALSE, 8, w, h, w * 3, nullptr, nullptr));
}
std::string jpegFromFile(const std::string& file, int side) {
    return jpeg(gdk_pixbuf_new_from_file_at_scale(file.c_str(), side, side, TRUE, nullptr));
}

void backgroundThread() {
    setpriority(PRIO_PROCESS, static_cast<id_t>(syscall(SYS_gettid)), 19);
    syscall(SYS_ioprio_set, 1, 0, 3 << 13);
}

void post(std::function<void()> fn) {
    g_idle_add(+[](gpointer d) -> gboolean {
        const std::unique_ptr<std::function<void()>> f(static_cast<std::function<void()>*>(d));
        (*f)();
        return G_SOURCE_REMOVE;
    }, new std::function<void()>(std::move(fn)));
}

} // namespace aq_video::platform
