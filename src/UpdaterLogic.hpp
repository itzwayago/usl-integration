#pragma once

#include <algorithm>
#include <cctype>
#include <optional>
#include <string>
#include <string_view>

namespace usl::updater {
    inline constexpr std::string_view OWNER_REPO = "itzwayago/usl-integration";
    inline constexpr std::string_view ASSET_NAME = "wayago.usl-integration.geode";
    inline constexpr std::string_view API_LATEST_URL = "https://api.github.com/repos/itzwayago/usl-integration/releases/latest";
    inline constexpr std::string_view WEB_LATEST_URL = "https://github.com/itzwayago/usl-integration/releases/latest";
    inline constexpr std::string_view RELEASES_PAGE_URL = "https://github.com/itzwayago/usl-integration/releases";

    inline std::string asciiLower(std::string_view text) {
        std::string out(text);
        for (char& ch : out) {
            ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        }
        return out;
    }

    inline std::string_view trimView(std::string_view sv) {
        while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.front()))) sv.remove_prefix(1);
        while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.back()))) sv.remove_suffix(1);
        return sv;
    }

    inline bool isAllowedHttpsUrl(std::string_view url) {
        constexpr std::string_view prefix = "https://";
        if (!url.starts_with(prefix)) return false;
        for (char c : url) {
            auto uc = static_cast<unsigned char>(c);
            if (uc <= 0x20 || uc == 0x7f) return false;
        }

        auto rest = url.substr(prefix.size());
        auto delim = rest.find_first_of("/?#");
        auto authority = delim == std::string_view::npos ? rest : rest.substr(0, delim);
        if (authority.empty()) return false;
        if (authority.find('@') != std::string_view::npos) return false;
        if (authority.find(':') != std::string_view::npos) return false;

        std::string host = asciiLower(authority);
        if (host.front() == '.' || host.back() == '.' || host.find("..") != std::string::npos) return false;
        for (char c : host) {
            bool ok = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '-';
            if (!ok) return false;
        }

        if (host == "github.com" || host == "api.github.com") return true;
        constexpr std::string_view ghUserContent = ".githubusercontent.com";
        if (host.size() > ghUserContent.size() && host.ends_with(ghUserContent)) return true;
        return false;
    }

    inline std::optional<std::string> parseTagFromLocation(std::string_view location) {
        location = trimView(location);
        if (location.empty()) return std::nullopt;
        if (location.find("://") != std::string_view::npos) {
            if (!isAllowedHttpsUrl(location)) return std::nullopt;
        } else if (!location.starts_with('/')) {
            return std::nullopt;
        }

        constexpr std::string_view marker = "/itzwayago/usl-integration/releases/tag/";
        auto lower = asciiLower(location);
        auto pos = lower.find(marker);
        if (pos == std::string::npos) return std::nullopt;

        auto tagPart = location.substr(pos + marker.size());
        auto stop = tagPart.find_first_of("/?#");
        if (stop != std::string_view::npos) {
            tagPart = tagPart.substr(0, stop);
        }
        if (tagPart.empty() || tagPart.size() > 64) return std::nullopt;
        if (tagPart.find("..") != std::string::npos) return std::nullopt;

        bool hasDot = false;
        for (size_t i = 0; i < tagPart.size(); ++i) {
            char c = tagPart[i];
            if (c == '.') hasDot = true;
            bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                      (c >= '0' && c <= '9') || c == '.' || c == '-' || c == '_';
            if (!ok) return std::nullopt;
        }
        char first = tagPart.front();
        if (!hasDot || !(std::isdigit(static_cast<unsigned char>(first)) || first == 'v' || first == 'V')) {
            return std::nullopt;
        }
        return std::string(tagPart);
    }

    inline std::optional<std::string> parseSha256Digest(std::string_view digest) {
        digest = trimView(digest);
        constexpr std::string_view shaPrefix = "sha256:";
        if (digest.size() >= shaPrefix.size() && asciiLower(digest.substr(0, shaPrefix.size())) == shaPrefix) {
            digest.remove_prefix(shaPrefix.size());
            digest = trimView(digest);
        }
        if (digest.size() != 64) return std::nullopt;
        std::string out(digest);
        for (char& ch : out) {
            if (ch >= 'A' && ch <= 'F') {
                ch = static_cast<char>(ch - 'A' + 'a');
            } else if (!((ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f'))) {
                return std::nullopt;
            }
        }
        return out;
    }

    inline std::string releaseDownloadUrl(std::string_view tag) {
        tag = trimView(tag);
        if (tag.empty()) return "";
        return std::string("https://github.com/itzwayago/usl-integration/releases/download/") +
               std::string(tag) + "/" + std::string(ASSET_NAME);
    }

    inline std::string releasePageUrl(std::string_view tag) {
        tag = trimView(tag);
        if (tag.empty()) return std::string(RELEASES_PAGE_URL);
        return std::string("https://github.com/itzwayago/usl-integration/releases/tag/") + std::string(tag);
    }

    inline std::string makeIncompatibleKey(std::string_view tag, std::string_view gdVersion, std::string_view geodeVersion) {
        return std::string(trimView(tag)) + "|" + std::string(trimView(gdVersion)) + "|" + std::string(trimView(geodeVersion));
    }

    inline std::string formatReleaseNotes(std::string_view raw, size_t maxLines = 7, size_t maxChars = 340) {
        std::string normalized;
        normalized.reserve(raw.size());
        for (size_t i = 0; i < raw.size(); ++i) {
            if (raw[i] == '\r') {
                if (i + 1 < raw.size() && raw[i + 1] == '\n') continue;
                normalized.push_back('\n');
            } else {
                normalized.push_back(raw[i]);
            }
        }

        std::string result;
        size_t lines = 0;
        bool truncated = false;
        size_t start = 0;
        while (start <= normalized.size()) {
            size_t end = normalized.find('\n', start);
            std::string_view line = end == std::string::npos
                ? std::string_view(normalized).substr(start)
                : std::string_view(normalized).substr(start, end - start);
            start = end == std::string::npos ? normalized.size() + 1 : end + 1;

            line = trimView(line);
            if (line.empty()) continue;
            if (asciiLower(line).find("full changelog") != std::string::npos) continue;

            while (!line.empty() && line.front() == '#') {
                line.remove_prefix(1);
            }
            line = trimView(line);
            if (line.empty()) continue;

            std::string cleaned;
            cleaned.reserve(line.size());
            for (size_t i = 0; i < line.size(); ++i) {
                if (i + 1 < line.size() && ((line[i] == '*' && line[i + 1] == '*') || (line[i] == '_' && line[i + 1] == '_'))) {
                    ++i;
                    continue;
                }
                if (line[i] == '`') continue;
                cleaned.push_back(line[i]);
            }
            if (cleaned.empty()) continue;

            if (lines >= maxLines) {
                truncated = true;
                break;
            }
            size_t needed = (result.empty() ? 0 : 1) + cleaned.size();
            if (result.size() + needed > maxChars) {
                if (result.empty() && maxChars > 3) {
                    result = cleaned.substr(0, maxChars - 3);
                }
                truncated = true;
                break;
            }
            if (!result.empty()) result.push_back('\n');
            result += cleaned;
            ++lines;
        }

        if (truncated && !result.empty()) {
            if (result.size() + 3 > maxChars && result.size() > 3) {
                result.resize(maxChars - 3);
            }
            result += "...";
        }
        return result;
    }
}
