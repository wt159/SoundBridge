#pragma once

// 歌词加载会话（规格 §8.12 / #655 / #659）：同目录 `.lrc` 优先、内嵌文本歌词兜底、
// 不合并的唯一实现。它持有已加载身份键与内嵌原文；只有身份键或内嵌原文变化才重载，
// 位置帧不触碰。读取文件走可注入的窄 seam，BOM 剥离、优先级、重载判定与三态结果
// 收成纯逻辑；窗口只把结果交给 `LyricsView` 并记日志。

#include "lyrics.h"

#include <functional>

enum class LyricsOutcome {
    Unchanged, // 身份键与内嵌原文都没变：本帧不重载（位置帧只推当前行）
    Empty,     // 无当前曲目：沉默口径，不显示占位文案
    NoLyrics,  // 两源皆无（定位失败 / 打开失败 / 空文件 / 零可读行）
    Lines      // 至少一源产出可读行
};

struct LyricsLoad {
    LyricsOutcome outcome = LyricsOutcome::Unchanged;
    /* 同目录定位到的 `.lrc` 路径（可能打开失败 / 零可读行）；未定位到为空串。 */
    QString locatedPath;
    /* 实际生效的来源路径：`.lrc` 命中时为文件路径，内嵌兜底或未加载时为空串。 */
    QString sourcePath;
    /* 定位到了 `.lrc` 但读取失败（窗口据此发 Warning）。 */
    bool openFailed = false;
    Lyrics lyrics;
};

class LyricsSession {
public:
    /* 文件读取缝：`path` 是定位到的 `.lrc` 绝对路径；成功返回 true 并写出 UTF-8
       原文（BOM 由会话剥离）。缺省读取真实文件系统。 */
    using Reader = std::function<bool(const QString &path, QString *content)>;

    explicit LyricsSession(Reader reader = Reader());

    /* 一次渲染帧：身份键或内嵌原文任一变化才加载，否则 Unchanged。 */
    LyricsLoad update(const QString &trackId, const QString &embeddedLyrics);

private:
    Reader m_reader;
    QString m_trackId;
    QString m_embedded;
};
