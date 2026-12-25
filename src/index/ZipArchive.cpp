#include "index/ZipArchive.hpp"
#include "core/NaturalSort.hpp"
#include "core/Types.hpp"
#include "core/Utf8.hpp"
#include "platform/Platform.hpp"

#include "miniz.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <unordered_map>

namespace kujira {

struct ZipArchive::Impl {
    mz_zip_archive archive{};
    FILE* file = nullptr;
};

namespace {

FILE* open_binary_read(const std::filesystem::path& path) {
#ifdef _WIN32
    return _wfopen(path.wstring().c_str(), L"rb");
#else
    return std::fopen(path.c_str(), "rb");
#endif
}

bool is_macos_junk_entry(const std::string& name) {
    if (name.rfind("__MACOSX/", 0) == 0) return true;
    auto slash = name.rfind('/');
    std::string base = (slash == std::string::npos) ? name : name.substr(slash + 1);
    return !base.empty() && base[0] == '.';
}

} // namespace

ZipArchive::~ZipArchive() {
    close();
}

bool ZipArchive::open(const std::filesystem::path& path) {
    close();

    FILE* fp = open_binary_read(path);
    if (!fp) return false;

    std::fseek(fp, 0, SEEK_END);
    long long fsize = 0;
#ifdef _WIN32
    fsize = _ftelli64(fp);
#else
    fsize = ftello(fp);
#endif
    std::fseek(fp, 0, SEEK_SET);
    if (fsize <= 0) {
        std::fclose(fp);
        return false;
    }

    auto* imp = new Impl{};
    imp->file = fp;
    std::memset(&imp->archive, 0, sizeof(imp->archive));

    if (!mz_zip_reader_init_cfile(&imp->archive, fp, static_cast<mz_uint64>(fsize), 0)) {
        std::fclose(fp);
        delete imp;
        return false;
    }

    impl_ = imp;
    is_open_ = true;
    return true;
}

void ZipArchive::close() {
    if (impl_) {
        if (is_open_) {
            mz_zip_reader_end(&impl_->archive);
        }
        if (impl_->file) {
            std::fclose(impl_->file);
        }
        delete impl_;
        impl_ = nullptr;
    }
    is_open_ = false;
}

std::vector<ZipEntryInfo> ZipArchive::list_image_entries() const {
    std::vector<ZipEntryInfo> entries;
    if (!is_open_ || !impl_) return entries;

    const mz_uint count = mz_zip_reader_get_num_files(&impl_->archive);
    entries.reserve(count);

    for (mz_uint i = 0; i < count; ++i) {
        if (mz_zip_reader_is_file_a_directory(&impl_->archive, i)) continue;
        mz_zip_archive_file_stat st{};
        if (!mz_zip_reader_file_stat(&impl_->archive, i, &st)) continue;
        std::string name(st.m_filename);
        if (name.empty() || name.back() == '/') continue;
        if (is_macos_junk_entry(name)) continue;
        if (!is_supported_image_name(name)) continue;
        // Zero-byte entries are valid zip members but useless as comic pages; skip
        // them at listing time so the reader never shows a page that fails to decode.
        if (st.m_uncomp_size == 0) continue;

        entries.push_back(ZipEntryInfo{
            std::move(name),
            static_cast<uint32_t>(i),
            static_cast<uint64_t>(st.m_uncomp_size),
        });
    }

    std::sort(entries.begin(), entries.end(), [](const ZipEntryInfo& a, const ZipEntryInfo& b) {
        return natural_less(a.name, b.name);
    });

    return entries;
}

bool ZipArchive::extract_entry(const std::string& entry_name, std::vector<uint8_t>& out_bytes) const {
    out_bytes.clear();
    if (!is_open_ || !impl_) return false;

    int idx = mz_zip_reader_locate_file(&impl_->archive, entry_name.c_str(), nullptr, 0);
    if (idx < 0) return false;

    // Guard against corrupted / zip-bomb entries allocating gigabytes in RAM.
    // Note: miniz grows the heap while decompressing, so a lying central directory can
    // still over-allocate transiently before the post-extract size check below fires;
    // the declared-size pre-check keeps the common case bounded.
    constexpr mz_uint64 kMaxExtractBytes = 128ULL * 1024ULL * 1024ULL;
    mz_zip_archive_file_stat st{};
    if (!mz_zip_reader_file_stat(&impl_->archive, static_cast<mz_uint>(idx), &st) ||
        st.m_uncomp_size == 0 || st.m_uncomp_size > kMaxExtractBytes) {
        return false;
    }

    size_t out_size = 0;
    void* mem = mz_zip_reader_extract_to_heap(&impl_->archive, static_cast<mz_uint>(idx), &out_size, 0);
    if (!mem || out_size == 0 || out_size > kMaxExtractBytes) {
        if (mem) mz_free(mem);
        return false;
    }

    out_bytes.resize(out_size);
    std::memcpy(out_bytes.data(), mem, out_size);
    mz_free(mem);
    return true;
}

std::vector<ZipEntryInfo> ZipArchive::list_images(const std::filesystem::path& archive_path) {
    struct CachedListing {
        int64_t mtime = 0;
        uint64_t size = 0;
        std::vector<ZipEntryInfo> entries;
    };
    static std::mutex cache_mu;
    static std::unordered_map<std::string, CachedListing> cache;

    std::error_code ec;
    const uint64_t fsz = std::filesystem::file_size(archive_path, ec);
    const int64_t mt = platform::file_mtime_seconds(archive_path);
    const std::string key = path_generic_utf8(archive_path);

    if (!ec && fsz > 0) {
        std::lock_guard<std::mutex> lock(cache_mu);
        if (auto it = cache.find(key); it != cache.end() &&
            it->second.mtime == mt && it->second.size == fsz) {
            return it->second.entries;
        }
    }

    ZipArchive za;
    if (!za.open(archive_path)) return {};
    auto entries = za.list_image_entries();

    if (!ec && fsz > 0) {
        std::lock_guard<std::mutex> lock(cache_mu);
        if (cache.size() >= 512) cache.clear();
        cache[key] = CachedListing{mt, fsz, entries};
    }
    return entries;
}

bool ZipArchive::extract_file(const std::filesystem::path& archive_path,
                              const std::string& entry_name,
                              std::vector<uint8_t>& out_bytes) {
    ZipArchive za;
    if (!za.open(archive_path)) return false;
    return za.extract_entry(entry_name, out_bytes);
}

} // namespace kujira
