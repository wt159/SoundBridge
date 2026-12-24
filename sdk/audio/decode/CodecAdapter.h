#pragma once

#include "AudioCommon.hpp"
#include "DecodeSupplyObserver.h"
#include "ExtractorHelper.hpp"
#include <atomic>
#include <cstddef>
#include <memory>

// 源格式 PCM 块（GLOSSARY「解码器内部」）：码流适配器一次拉取交出的单元。
// planar 帧（FLAC / Vorbis / FFmpeg）或 interleaved 字节（PCM），保持解码产物的
// 原始布局与采样率，尚未重采样，也没有 ring 口径。
// 生命周期：Planar 的 lineData 指向适配器持有的帧缓冲，有效期到下一次 nextChunk()；
// Interleaved 的 data 指向适配器持有的当前包，有效期到 releaseChunk()。
struct SourcePcmChunk {
    enum class Layout { Planar, Interleaved };
    Layout layout;
    // Planar：这一帧的规格与各声道平面指针。
    AudioSpec spec;
    uint8_t **lineData;
    // Interleaved：原始字节。
    const char *data;
    size_t size;

    SourcePcmChunk()
        : layout(Layout::Interleaved)
        , spec()
        , lineData(nullptr)
        , data(nullptr)
        , size(0)
    {
    }
};

class CodecAdapter;

// 适配器协议回调面（GLOSSARY「适配器协议」）：适配器在自己的 `seek()` / `endOfStream()`
// 里按格式时序调用这些原子动作与事实查询；播放任务泵与解码量测仪器各自实现。
// 调用方不按格式分支，只负责动作本身与状态收口。
class CodecAdapterHost {
public:
    enum class EofDiagnosis {
        NotHandled, // 不走读诊断旁路（普通文件 / 量测仪器）
        ContinueLoop, // 旁路已处理（重连成功 / 被取消）：调用方继续主循环
        Stop // 旁路已定错：调用方退出主循环
    };

    virtual ~CodecAdapterHost() { }

    // —— 定位协议的原子动作 ——
    // LIVE 直通流（无限时长 + 支持重连）：格式可据此短路 seek。
    virtual bool livePassthrough() const                         = 0;
    virtual uint64_t durationMs() const                          = 0;
    // 进入 SEEKING 并等定位窗口（12ms），让消费端先看到状态。
    virtual void enterSeeking()                                  = 0;
    // 输出阶段开定位：replay = 需要从源游标起点重放。
    virtual void beginOutputSeek(uint64_t targetMs, bool replay) = 0;
    virtual void clearAbort()                                    = 0;
    virtual void markDecoding()                                  = 0;

    // —— EOS 协议的原子动作 / 查询 ——
    // 读诊断旁路（消费一次读错误；LIVE 上失败进重连状态机）。
    virtual EofDiagnosis diagnoseEof(CodecAdapter &adapter) = 0;
    virtual bool stopRequested() const                      = 0;
    virtual bool abortRequested() const                     = 0;
    virtual bool seekPending() const                        = 0;

    // —— 共用出口 ——
    // 汇总 EOS：md5Mismatch 由适配器给出（仅 FLAC 可能为真）。
    virtual void finishAtEndOfStream(bool md5Mismatch) = 0;
    // 定位 / 冲刷失败：泵按 DataCorrupted 收口，量测仪器按一次失败收口。
    virtual void reportError(const char *detail)       = 0;
};

// 码流适配器（CodecAdapter 接缝）：播放任务泵与某一种 codec 之间的窄 pull 式接口。
// 适配器自己持有格式对象，从泵给的拉取里取数；格式时序经 **适配器协议**
// (`seek` / `canPull` / `endOfStream`) 驱动 `CodecAdapterHost` 的原子动作。
class CodecAdapter {
public:
    enum class Status {
        Chunk, // 产出一块源格式 PCM（out 有效）
        HoleSkipped, // 坏页/坏包已跳过，后面还有数据
        EndOfStream, // 序列耗尽
        Error, // 解码或冲刷失败（detail 由 decodeErrorDetail() 给出）
        Continue // 本次拉取没有产出（例如只处理了 metadata），泵继续下一拍
    };
    // 协议方法的循环控制：Continue = 主循环继续下一拍；Stop = 退出主循环。
    enum class LoopAction { Continue, Stop };

    virtual ~CodecAdapter() { }

    // 打开：创建格式对象与包游标；失败时 detail 由 initErrorDetail() 给出。
    virtual bool open()                           = 0;
    // 拉取下一块。out 在返回 Chunk 时有效，调用方消费完必须调用 releaseChunk()。
    virtual Status nextChunk(SourcePcmChunk &out) = 0;
    // 释放当前块背后的包持有（interleaved 包在输出阶段写完 ring 之后才放）。
    virtual void releaseChunk() { }
    // 格式定位协议：是否短路、输出阶段是否重放、取消位何时清、状态何时切、
    // 越界是否交 EOS 汇总，都由适配器自己按格式时序完成。
    virtual LoopAction seek(const AudioSpec &sourceSpec, uint64_t targetMs, CodecAdapterHost &host)
        = 0;
    // 供给节拍协议：此刻是否可拉下一块（默认恒可；逐包适配器按 ring 空间把门）。
    virtual bool canPull(size_t availableWrite, size_t minWriteSpace) const
    {
        (void)availableWrite;
        (void)minWriteSpace;
        return true;
    }
    // 序列末尾协议：是否先冲刷、是否走读诊断旁路、何时汇总都在适配器里。
    virtual LoopAction endOfStream(CodecAdapterHost &host) = 0;
    // LIVE 重连成功后的游标/解码器重置；失败按预算耗尽处置。
    virtual bool onReconnected() { return true; }

    virtual const char *initErrorDetail() const { return "decode init failed"; }
    virtual const char *decodeErrorDetail() const { return "decode failed"; }
};

// codec 能力策略（解码器内部）：同一个 codec 的适配器种类、是否信任提取器声明的 PCM 格式、
// ring 写入空间下限，这三种事实只在 codecPolicyFor() 算一次；播放任务泵与 PCM 输出阶段只读取
// 策略值，不再各自 switch AudioCodecID（新增 codec 只改策略表）。
enum class CodecAdapterKind { None, Flac, Vorbis, Pcm, Ffmpeg };

struct CodecPolicy {
    CodecAdapterKind adapterKind;
    bool trustsExtractorPcmFormat;
    size_t minWriteSpaceBytes;
};

// 按 codec 与包供给形态（packetCount）计算能力策略；分支顺序与旧 createCodecAdapter /
// calculateMinWriteSpace 的判定逐字一致（NONE 且 count != 0 走 PCM；unknown 或 MP3/AAC
// 且有包走 FFmpeg；FLAC/VORBIS 忽略 packetCount）。
CodecPolicy codecPolicyFor(AudioCodecID codecId, size_t packetCount);

// 按 codec 与包供给形态选适配器；选型规则只经 codecPolicyFor() 一处，这里按策略种类实例化。
// 返回 nullptr 表示提取器既不提供可识别的供给形态，按 decode failed 收场。
std::unique_ptr<CodecAdapter> createCodecAdapter(AudioCodecID codecId, ExtractorHelper *extractor,
                                                 DecodeSupplyObserver *observer,
                                                 const AudioSpec &sourceSpec,
                                                 std::atomic<bool> *abortFlag);
