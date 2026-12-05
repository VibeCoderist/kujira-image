#pragma once

#include <filesystem>
#include <string>
#include <unordered_map>
#include <vector>

namespace kujira {

struct LanguageMeta {
    std::string code; // e.g. "en", "nb", "de"
    std::string name; // Native display name, e.g. "English", "Norsk", "Deutsch"
    std::filesystem::path file_path;
};

// Simple, pluggable file-per-language localization manager.
// Drop any new "<code >.lang" file (key = value UTF-8) into lang/ and it is auto-discovered.
class I18n {
public:
    static I18n& instance();

    // Scans candidate lang/ directories and discovers all available *.lang files.
    void discover(const std::filesystem::path& exe_dir = {});

    // Loads language by code (e.g. "en", "nb"). Falls back to built-in English for missing keys.
    bool set_language(const std::string& code);

    const std::string& current_code() const noexcept { return current_code_; }
    std::string current_name() const;
    const std::vector<LanguageMeta>& available_languages() const noexcept { return languages_; }

    // Cycles to the next discovered language and returns its code.
    std::string cycle_language();

    // Translates a key; returns fallback (or key itself) if not found.
    std::string tr(const std::string& key, const std::string& fallback = {}) const;

    // Simple "{0}" / "{1}" placeholder formatting helper.
    std::string tr_fmt(const std::string& key,
                       const std::string& arg0,
                       const std::string& arg1 = {}) const;

private:
    I18n();
    void load_builtin_english();
    bool parse_lang_file(const std::filesystem::path& path,
                         std::unordered_map<std::string, std::string>& out_map,
                         LanguageMeta* out_meta = nullptr) const;

    std::vector<LanguageMeta> languages_;
    std::string current_code_ = "en";
    std::unordered_map<std::string, std::string> fallback_en_;
    std::unordered_map<std::string, std::string> active_;
};

inline std::string tr(const std::string& key, const std::string& fallback = {}) {
    return I18n::instance().tr(key, fallback);
}

inline std::string tr_fmt(const std::string& key,
                          const std::string& arg0,
                          const std::string& arg1 = {}) {
    return I18n::instance().tr_fmt(key, arg0, arg1);
}

} // namespace kujira
