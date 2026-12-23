#pragma once

#include <cctype>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>

// 网络音频源（HttpSource / UrlSource / ProbeSource）共用的纯规则（无 I/O、无状态）：
// URL 路径与扩展名、清单扩展名判定、响应/清单前缀（UTF-8 BOM + 空白后 #EXTM3U / <?xml）。
// 规则只在这一份头里维护；适配器与分派层都只向下依赖它，不互相反向依赖。
namespace source_url_rules {

// URL 的路径部分：有 "://" 时取 scheme 之后首个 '/' 起的路径，无则原样返回；
// 再剥 '#' 与 '?'；空路径归 "/"。
inline std::string urlPath(const std::string &url)
{
    const size_t schemeEnd = url.find("://");
    if (schemeEnd == std::string::npos)
        return url;
    const size_t slash = url.find('/', schemeEnd + 3);
    std::string path   = (slash == std::string::npos) ? std::string("/") : url.substr(slash);
    const size_t frag  = path.find('#');
    if (frag != std::string::npos)
        path = path.substr(0, frag);
    const size_t q = path.find('?');
    if (q != std::string::npos)
        path = path.substr(0, q);
    if (path.empty())
        path = "/";
    return path;
}

// 最后一段的小写扩展名（含点）；点在最后斜杠之前或无点返回空串。
inline std::string pathExtensionLower(const std::string &path)
{
    const size_t slash = path.rfind('/');
    const size_t dot   = path.rfind('.');
    if (dot == std::string::npos)
        return std::string();
    if (slash != std::string::npos && dot < slash)
        return std::string();
    std::string ext;
    for (size_t i = dot; i < path.size(); ++i) {
        ext += (char)std::tolower((unsigned char)path[i]);
    }
    return ext;
}

// 路径级清单判定（先用剥 '#' / '?' 后的路径算扩展名）：以 .m3u8 / .mpd 结尾。
inline bool isPlaylistExtension(const std::string &path)
{
    std::string p     = path;
    const size_t frag = p.find('#');
    if (frag != std::string::npos)
        p = p.substr(0, frag);
    const size_t q = p.find('?');
    if (q != std::string::npos)
        p = p.substr(0, q);
    const std::string ext = pathExtensionLower(p);
    return ext == ".m3u8" || ext == ".mpd";
}

// URL 级清单判定：URL 路径（剥 query/fragment）以 .m3u8 / .mpd 结尾。
inline bool isPlaylistExtensionUrl(const std::string &url)
{
    const std::string ext = pathExtensionLower(urlPath(url));
    return ext == ".m3u8" || ext == ".mpd";
}

// .mpd 专属判定（P4 未重开）：分派据此维持 P0 网络外拒绝。
inline bool isMpdExtensionUrl(const std::string &url)
{
    return pathExtensionLower(urlPath(url)) == ".mpd";
}

// 跳过开头的 UTF-8 BOM（EF BB BF）与空格 / Tab / CR / LF 后的偏移。
inline std::size_t skipBomAndBlank(const uint8_t *data, std::size_t size)
{
    if (data == nullptr)
        return 0;
    std::size_t i = 0;
    if (size >= 3 && data[0] == 0xEF && data[1] == 0xBB && data[2] == 0xBF) {
        i = 3;
    }
    while (i < size && (data[i] == ' ' || data[i] == '\t' || data[i] == '\r' || data[i] == '\n')) {
        ++i;
    }
    return i;
}

// 跳过 BOM / 空白后是否以 #EXTM3U 起始（LIVE 正面特征集要求 #EXTM3U，不含 <?xml）。
inline bool isExtM3uStart(const uint8_t *data, std::size_t size)
{
    if (data == nullptr)
        return false;
    const std::size_t i = skipBomAndBlank(data, size);
    if (size - i < 7)
        return false;
    return std::memcmp(data + i, "#EXTM3U", 7) == 0;
}

// 跳过 BOM / 空白后是否严格以 #EXTM3U 或 <?xml 起始（清单类判别）。
inline bool isPlaylistStart(const uint8_t *data, std::size_t size)
{
    if (data == nullptr)
        return false;
    const std::size_t i     = skipBomAndBlank(data, size);
    const std::size_t avail = size - i;
    const char *body        = reinterpret_cast<const char *>(data + i);
    const bool extm3u       = avail >= 7 && std::memcmp(body, "#EXTM3U", 7) == 0;
    const bool xml          = avail >= 5 && std::memcmp(body, "<?xml", 5) == 0;
    return extm3u || xml;
}

} // namespace source_url_rules
