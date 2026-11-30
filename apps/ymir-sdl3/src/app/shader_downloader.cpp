#include "shader_downloader.hpp"

#include <ymir/util/dev_log.hpp>
#include <ymir/util/thread_name.hpp>
#include <ymir/version.hpp>

#include <curl/curl.h>
#include <miniz/miniz.h>

#include <fmt/format.h>
#include <fmt/std.h>

#include <cstdio>
#include <memory>

namespace app {

namespace grp {

    // -----------------------------------------------------------------------------
    // Dev log groups

    struct base {
        static constexpr bool enabled = true;
        static constexpr devlog::Level level = devlog::level::debug;
    };

    struct shader_dl : public base {
        static constexpr std::string_view name = "ShaderDownload";
    };

} // namespace grp

namespace {

    struct FileCloser {
        void operator()(std::FILE *file) const {
            std::fclose(file);
        }
    };
    using UniqueFile = std::unique_ptr<std::FILE, FileCloser>;

    UniqueFile OpenFile(const std::filesystem::path &path, bool write) {
#ifdef _WIN32
        std::FILE *file = nullptr;
        if (_wfopen_s(&file, path.c_str(), write ? L"wb" : L"rb") != 0) {
            return {};
        }
        return UniqueFile{file};
#else
        return UniqueFile{std::fopen(path.c_str(), write ? "wb" : "rb")};
#endif
    }

    // Returns the archive entry name as a relative path, or an empty path if it would escape the output folder
    std::filesystem::path SafeRelativePath(const char *entryName) {
        const std::filesystem::path path = std::filesystem::path{std::u8string_view{
                                                                     reinterpret_cast<const char8_t *>(entryName)}}
                                               .lexically_normal();
        if (path.empty() || path.is_absolute() || path.has_root_name() || path.has_root_directory()) {
            return {};
        }
        for (const auto &part : path) {
            if (part == "..") {
                return {};
            }
        }
        return path;
    }

} // namespace

ShaderDownloader::~ShaderDownloader() {
    Cancel();
    if (m_thread.joinable()) {
        m_thread.join();
    }
}

void ShaderDownloader::Start(std::filesystem::path outputPath) {
    if (m_busy.exchange(true)) {
        return;
    }
    if (m_thread.joinable()) {
        m_thread.join();
    }
    m_cancel = false;
    {
        std::unique_lock lock{m_statusMutex};
        m_status = {.state = State::Downloading, .progress = -1.0f, .outputPath = outputPath};
    }
    m_thread = std::thread{[this, outputPath = std::move(outputPath)] {
        util::SetCurrentThreadName("Shader downloader");
        Run(outputPath);
        m_busy = false;
    }};
}

void ShaderDownloader::Cancel() {
    m_cancel = true;
}

bool ShaderDownloader::IsBusy() const {
    return m_busy;
}

ShaderDownloader::Status ShaderDownloader::GetStatus() const {
    std::unique_lock lock{m_statusMutex};
    return m_status;
}

void ShaderDownloader::SetState(State state, float progress, std::string message) {
    std::unique_lock lock{m_statusMutex};
    m_status.state = state;
    m_status.progress = progress;
    m_status.message = std::move(message);
}

void ShaderDownloader::SetProgress(float progress) {
    std::unique_lock lock{m_statusMutex};
    m_status.progress = progress;
}

void ShaderDownloader::Run(std::filesystem::path outputPath) {
    std::error_code error{};
    const std::filesystem::path parentPath = outputPath.parent_path();
    std::filesystem::create_directories(parentPath, error);
    if (error) {
        SetState(State::Failed, 0.0f, fmt::format("Could not create folder {}: {}", parentPath, error.message()));
        return;
    }

    const std::filesystem::path zipPath = std::filesystem::path{outputPath} += ".download.zip";
    const std::filesystem::path tempPath = std::filesystem::path{outputPath} += ".new";
    const std::filesystem::path oldPath = std::filesystem::path{outputPath} += ".old";

    auto cleanup = [&] {
        std::error_code ignored{};
        std::filesystem::remove(zipPath, ignored);
        std::filesystem::remove_all(tempPath, ignored);
    };

    // ---------------------------------------------------------------------------------------------------------------
    // Download

    devlog::info<grp::shader_dl>("Downloading {} to {}", kPackageURL, zipPath);
    {
        UniqueFile file = OpenFile(zipPath, true);
        if (!file) {
            SetState(State::Failed, 0.0f, fmt::format("Could not create {}", zipPath));
            return;
        }

        CURL *curl = curl_easy_init();
        if (curl == nullptr) {
            SetState(State::Failed, 0.0f, "Could not initialize the download");
            cleanup();
            return;
        }
        curl_easy_setopt(curl, CURLOPT_URL, kPackageURL);
        curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
        curl_easy_setopt(curl, CURLOPT_FAILONERROR, 1L);
        curl_easy_setopt(curl, CURLOPT_USERAGENT, "ymir-libcurl-agent/" Ymir_VERSION);
        curl_easy_setopt(curl, CURLOPT_SSL_OPTIONS, CURLSSLOPT_NATIVE_CA);
        curl_easy_setopt(curl, CURLOPT_WRITEDATA, file.get());
        curl_easy_setopt(
            curl, CURLOPT_WRITEFUNCTION, +[](char *data, size_t size, size_t nmemb, void *clientp) -> size_t {
                return std::fwrite(data, size, nmemb, static_cast<std::FILE *>(clientp));
            });
        curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
        curl_easy_setopt(curl, CURLOPT_XFERINFODATA, this);
        curl_easy_setopt(
            curl, CURLOPT_XFERINFOFUNCTION,
            +[](void *clientp, curl_off_t dltotal, curl_off_t dlnow, curl_off_t, curl_off_t) -> int {
                auto *self = static_cast<ShaderDownloader *>(clientp);
                self->SetProgress(dltotal > 0 ? static_cast<float>(dlnow) / static_cast<float>(dltotal) : -1.0f);
                return self->m_cancel ? 1 : 0;
            });

        const CURLcode result = curl_easy_perform(curl);
        curl_easy_cleanup(curl);
        file.reset();

        if (m_cancel) {
            SetState(State::Canceled, 0.0f);
            cleanup();
            return;
        }
        if (result != CURLE_OK) {
            SetState(State::Failed, 0.0f, fmt::format("Download failed: {}", curl_easy_strerror(result)));
            cleanup();
            return;
        }
    }

    // ---------------------------------------------------------------------------------------------------------------
    // Extract into a temporary folder

    SetState(State::Extracting, 0.0f);
    devlog::info<grp::shader_dl>("Extracting to {}", tempPath);
    std::filesystem::remove_all(tempPath, error);
    error.clear();
    std::filesystem::create_directories(tempPath, error);
    if (error) {
        SetState(State::Failed, 0.0f, fmt::format("Could not create folder {}: {}", tempPath, error.message()));
        cleanup();
        return;
    }

    // mz_zip_reader_init_cfile does not take ownership of the FILE; it must outlive the archive reader
    UniqueFile zipFile = OpenFile(zipPath, false);
    mz_zip_archive zip{};
    {
        if (!zipFile || !mz_zip_reader_init_cfile(&zip, zipFile.get(), 0, MZ_ZIP_FLAG_DO_NOT_SORT_CENTRAL_DIRECTORY)) {
            zipFile.reset();
            SetState(State::Failed, 0.0f, "The downloaded file is not a valid zip archive");
            cleanup();
            return;
        }
    }
    const mz_uint numFiles = mz_zip_reader_get_num_files(&zip);
    size_t extracted = 0;
    std::string failure;
    for (mz_uint i = 0; i < numFiles && failure.empty(); i++) {
        if (m_cancel) {
            break;
        }
        SetProgress(static_cast<float>(i) / static_cast<float>(numFiles));

        mz_zip_archive_file_stat stat{};
        if (!mz_zip_reader_file_stat(&zip, i, &stat)) {
            failure = fmt::format("Could not read entry {} of the archive", i);
            break;
        }
        const std::filesystem::path relPath = SafeRelativePath(stat.m_filename);
        if (relPath.empty()) {
            devlog::warn<grp::shader_dl>("Skipping unsafe archive entry {}", stat.m_filename);
            continue;
        }
        const std::filesystem::path target = tempPath / relPath;
        if (stat.m_is_directory) {
            std::filesystem::create_directories(target, error);
            continue;
        }
        std::filesystem::create_directories(target.parent_path(), error);
        UniqueFile out = OpenFile(target, true);
        if (!out) {
            failure = fmt::format("Could not create {}", target);
            break;
        }
        if (!mz_zip_reader_extract_to_cfile(&zip, i, out.get(), 0)) {
            failure = fmt::format("Could not extract {}: {}", stat.m_filename,
                                  mz_zip_get_error_string(mz_zip_get_last_error(&zip)));
            break;
        }
        ++extracted;
    }
    mz_zip_reader_end(&zip);
    zipFile.reset();

    if (m_cancel) {
        SetState(State::Canceled, 0.0f);
        cleanup();
        return;
    }
    if (!failure.empty()) {
        SetState(State::Failed, 0.0f, failure);
        cleanup();
        return;
    }

    // ---------------------------------------------------------------------------------------------------------------
    // Replace the previous shader folder

    std::filesystem::remove_all(oldPath, error);
    error.clear();
    if (std::filesystem::exists(outputPath)) {
        std::filesystem::rename(outputPath, oldPath, error);
        if (error) {
            SetState(State::Failed, 0.0f,
                     fmt::format("Could not replace {}: {}. Close any program using files in it and try again.",
                                 outputPath, error.message()));
            cleanup();
            return;
        }
    }
    std::filesystem::rename(tempPath, outputPath, error);
    if (error) {
        // Put the previous version back
        std::error_code ignored{};
        std::filesystem::rename(oldPath, outputPath, ignored);
        SetState(State::Failed, 0.0f, fmt::format("Could not move the shaders into {}: {}", outputPath, error.message()));
        cleanup();
        return;
    }
    std::filesystem::remove_all(oldPath, error);
    cleanup();

    devlog::info<grp::shader_dl>("Extracted {} files to {}", extracted, outputPath);
    SetState(State::Done, 1.0f, fmt::format("{} files", extracted));
}

} // namespace app
