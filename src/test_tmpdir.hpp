#pragma once
/**
 * @file test_tmpdir.hpp
 * @brief Folyamatonként egyedi ideiglenes mappa tesztekhez (PID + időbélyeg), amely kilépéskor törlődik.
 *
 * Két párhuzamosan futó tesztfolyamat így nem írja felül és nem törli egymás ideiglenes fájljait a közös /tmp-ben.
 */
#include <chrono>
#include <filesystem>
#include <string>

#if defined(_WIN32)
#include <process.h>
#define AQ_TEST_TMP_GETPID _getpid
#else
#include <unistd.h>
#define AQ_TEST_TMP_GETPID getpid
#endif

namespace aq_test {

class ProcessTempDir {
public:
    explicit ProcessTempDir(const char* prefix) {
        std::error_code ec;
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        const std::string name = std::string(prefix && *prefix ? prefix : "aq_test") + "_" +
                                 std::to_string(static_cast<long long>(AQ_TEST_TMP_GETPID())) + "_" +
                                 std::to_string(static_cast<long long>(stamp));
        path_ = std::filesystem::temp_directory_path(ec) / name;
        std::filesystem::create_directories(path_, ec);
    }

    ~ProcessTempDir() {
        std::error_code ec;
        std::filesystem::remove_all(path_, ec);
    }

    ProcessTempDir(const ProcessTempDir&) = delete;
    ProcessTempDir& operator=(const ProcessTempDir&) = delete;

    const std::filesystem::path& path() const { return path_; }

private:
    std::filesystem::path path_;
};

/** A folyamat saját, egyszer létrehozott ideiglenes mappája; a folyamat végén törlődik. */
inline const std::filesystem::path& tempRoot(const char* prefix = "aq_test") {
    static ProcessTempDir dir(prefix);
    return dir.path();
}

} // namespace aq_test
