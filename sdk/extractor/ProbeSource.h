#pragma once

#include "../ErrorCode.hpp"
#include "DataSource.hpp"
#include <memory>
#include <string>

namespace sdk {

// http(s) 数据源分派结果（P2-1→P3，#144/#152 / 规格 §9）：resolve() 一次给出
// 选中的数据源、生效扩展名与分派级拒绝原因；终止源自身的打开失败（initCheck）
// 仍由调用方 probeMusicFile 判定并映射 openFailureDetailForStatus。
struct ProbeResolution {
    ProbeResolution()
        : extension()
        , errorCode(ErrorCode::Ok)
        , detail()
    {
    }
    std::shared_ptr<DataSource> source;
    std::string extension;
    ErrorCode errorCode;
    std::string detail;
};

// 数据源分派单点：按 URL scheme / .mpd 扩展名 / 清单内容把路径分到
// FileSource / HttpSource / UrlSource，并给出按内容判定的注册扩展名。
class ProbeSource {
public:
    // probeMusicFile 的数据源分派单点（P2-1→P3，#144/#152 / 规格 §9）：
    // - http:// 且非 .mpd URL：由 UrlSource 构造期一次性头部嗅探做内容层判定——
    //   VOD 特征（ENDLIST / PLAYLIST-TYPE:VOD）→ UrlSource 直通路径；
    //   LIVE 正面特征（#EXTM3U + 无 ENDLIST/VOD + 至少一条分片/variant 行，
    //   EVENT 归 LIVE，D17/D18）→ UrlSource 直通路径放行，durationMs==0；
    //   伪清单 / 坏清单 → FileOpenFailed 明确拒绝，不回退；
    //   嗅探失败 / 非清单内容 → HttpSource 探测层（P0 二选一），探测命中 Icy-*
    //   时改走原生 URL 层直通（D19：明确拒绝自定义 AVIO 路径，不静默回退）；
    // - .mpd（P4 未重开）与 https:// 维持 P0 网络外拒绝（requestCount()==0 判据不动）；
    // - 其它路径 → FileSource。
    // 成功时 errorCode == ErrorCode::Ok、source 非空；清单 / ICY 直通改写
    // extension 为 "m3u8"（按内容走注册表），其余沿用传入的 extensionName。
    static ProbeResolution resolve(const std::string &musicPath, const std::string &extensionName);
};

} // namespace sdk
