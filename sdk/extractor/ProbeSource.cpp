#include "ProbeSource.h"
#include "FileSource.h"
#include "HttpSource.h"
#include "SourceUrlRules.hpp"
#include "UrlSource.h"

namespace sdk {

ProbeResolution ProbeSource::resolve(const std::string &musicPath, const std::string &extensionName)
{
    ProbeResolution result;
    result.extension = extensionName;

    const bool isHttp  = musicPath.rfind("http://", 0) == 0;
    const bool isHttps = musicPath.rfind("https://", 0) == 0;
    if (isHttp && !source_url_rules::isMpdExtensionUrl(musicPath)) {
        std::unique_ptr<UrlSource> urlSource(new UrlSource(musicPath.c_str()));
        if (urlSource->initCheck() == sdk_utils::OK && urlSource->headLooksLikePlaylist()) {
            if (urlSource->headHasVodFeatures() || urlSource->headLooksLikeLivePlaylist()) {
                result.source    = std::shared_ptr<DataSource>(urlSource.release());
                // 清单内容已确认为 m3u8（VOD 或 LIVE/EVENT 直通）：按内容走注册表，
                // 不用 URL 上的扩展名；LIVE 的无限流语义由解码线程状态机承接。
                result.extension = "m3u8";
                return result;
            }
            // 伪清单 / 坏清单（#EXTM3U 起始但不满足 VOD 或 LIVE 正面特征集）：
            // 明确拒绝不回退（规格 §9.1：防止空清单无限重试）。
            result.errorCode = ErrorCode::FileOpenFailed;
            result.detail    = "playlist content has neither VOD nor LIVE features";
            return result;
        }
        // 与迁移前一致：嗅探未命中时先释放 UrlSource，再建 HttpSource 探测。
        urlSource.reset();

        std::unique_ptr<HttpSource> httpSource(new HttpSource(musicPath.c_str()));
        if (httpSource->initCheck() != sdk_utils::OK && httpSource->icyDetected()) {
            // P3 ICY（#152 D19）：探测命中 Icy-* → 这是无限直播流，明确拒绝
            // 自定义 AVIO 路径（要求已知长度 + Range/206），改走原生 URL 层
            // 直通提取器（avformat_open_input 自动探测 demuxer，复用同一
            // 诊断旁路），不静默回退。
            httpSource.reset();
            std::unique_ptr<UrlSource> icySource(new UrlSource(musicPath.c_str()));
            if (icySource->initCheck() == sdk_utils::OK) {
                result.source    = std::shared_ptr<DataSource>(icySource.release());
                // 按内容映射注册键：ICY 不带 .m3u8 扩展名，直通提取器靠
                // 自动探测承载（HlsExtractor 的 P3 直通职能）。
                result.extension = "m3u8";
                return result;
            }
            result.errorCode = ErrorCode::FileOpenFailed;
            result.detail    = "icy source native url open failed";
            return result;
        }
        result.source = std::shared_ptr<DataSource>(httpSource.release());
        return result;
    }
    if (isHttp || isHttps) {
        result.source.reset(new HttpSource(musicPath.c_str()));
    } else {
        result.source.reset(new FileSource(musicPath.c_str()));
    }
    return result;
}

} // namespace sdk
