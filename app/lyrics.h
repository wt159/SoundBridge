#pragma once

// 歌词（规格 §8.12 / 执行票 #438）。
//
// 唯一数据源是同目录的 `.lrc` 文件——内嵌 tag（USLT / LYRICS / ©lyr / APEv2）
// 逐格式取证全为零基础，不在本期范围。本节只做「定位 + 解析 + 当前行」三段，
// 全部为纯函数或只读文件系统访问，不碰 SDK 公开面（ABI 保持 2）。

#include <QString>
#include <QVector>

/* 一行歌词。`timeMs < 0` ⇒ 该行无时间标签（纯文本歌词档）。
   显式构造函数不可省：C++11 下带 NSDMI 的类不是聚合，花括号初始化会编译失败。 */
struct LyricLine {
    LyricLine() = default;
    LyricLine(qint64 time, const QString &body)
        : timeMs(time)
        , text(body)
    {
    }

    qint64 timeMs = -1;
    QString text;
};

/* `parseLrc()` 的结果。`timed == false` ⇒ 全文件无时间标签，按静态文本逐行呈现。 */
struct Lyrics {
    QVector<LyricLine> lines;
    bool timed = false;

    bool isEmpty() const { return lines.isEmpty(); }

    /* 当前行下标 = 最后一个 `timeMs <= positionMs` 的行；首行之前返回 -1
       （前奏无高亮）。`timed == false` 恒返回 -1。 */
    int lineIndexAt(qulonglong positionMs) const;
};

/* 解析 LRC 文本（纯函数，见 §8.12「解析口径」表）。
   时间标签：[mm:ss] / [mm:ss.x] / [mm:ss.xx] / [mm:ss.xxx] / [mm:ss:xx]；
   小数段按「秒的小数部分」右补零到 3 位。一行多个标签展开成多行。
   [offset:+/-ms] 全文件生效，换算为 max(0, 标签时间 - offset)。
   任何非时间方括号组（[ti:] / [ar:] / 未知组）⇒ 该整行忽略。
   裸文本行只有在全文件无时间标签时才保留（`timed == false`）。 */
Lyrics parseLrc(const QString &content);

/* 同目录 `.lrc` 定位（见 §8.12「数据来源」）。
   入参是 `TrackInfo::id`：归一化绝对路径，**大小写已折叠**，故不能拼路径后
   exists()——必须枚举目录并忽略大小写比较基名。基名 = 文件名去掉最后一个扩展名。
   接受 `<基名>.lrc` 与 `<基名>.<lang>.lrc`，精确匹配优先。
   网络曲目（http/https）与无目录段的 id 一律返回空串。 */
QString locateLrcFile(const QString &trackId);
