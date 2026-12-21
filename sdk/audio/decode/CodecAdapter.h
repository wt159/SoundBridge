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

// 码流适配器（CodecAdapter 接缝）：播放任务泵与某一种 codec 之间的窄 pull 式接口。
// 适配器自己持有格式对象，从泵给的拉取里取数，不回调泵。
class CodecAdapter {
public:
    enum class Status {
        Chunk,        // 产出一块源格式 PCM（out 有效）
        HoleSkipped,  // 坏页/坏包已跳过，后面还有数据
        EndOfStream,  // 序列耗尽
        Error,        // 解码或冲刷失败（detail 由 decodeErrorDetail() 给出）
        Continue      // 本次拉取没有产出（例如只处理了 metadata），泵继续下一拍
    };

    virtual ~CodecAdapter() { }

    // 打开：创建格式对象与包游标；失败时 detail 由 initErrorDetail() 给出。
    virtual bool open() = 0;
    // 拉取下一块。out 在返回 Chunk 时有效，调用方消费完必须调用 releaseChunk()。
    virtual Status nextChunk(SourcePcmChunk &out) = 0;
    // 释放当前块背后的包持有（interleaved 包在输出阶段写完 ring 之后才放）。
    virtual void releaseChunk() { }
    // 定位：sourceSpec 是当前源规格（首帧实测可能已覆盖声明值）。
    virtual bool seekTo(const AudioSpec &sourceSpec, uint64_t targetMs) = 0;
    // 序列末尾冲刷内部延迟的帧（只有 FFmpeg 适配器有实际动作）。
    virtual bool flush() { return true; }
    // EOS 处询问整段校验结果（FLAC 的 STREAMINFO MD5）。
    virtual bool md5Mismatch() { return false; }
    // LIVE 重连成功后的游标/解码器重置；失败按预算耗尽处置。
    virtual bool onReconnected() { return true; }

    // —— 策略位：让统一泵保留各格式既有语义 ——
    virtual bool needsFlush() const { return false; }
    virtual bool usesReadDiagnostics() const { return false; }
    // 拉取前是否先看 ring 空间再拉下一块：只有逐包 pull 的 PCM / FFmpeg 旧循环有这道门；
    // FLAC / Vorbis 旧循环没有，它们在输出阶段写 ring 时阻塞等待空间。
    virtual bool usesBackpressureGate() const { return false; }
    virtual bool liveSeekShortCircuit() const { return false; }
    virtual bool replayOnSeek() const { return false; }
    virtual bool clearAbortAfterSeek() const { return false; }
    virtual bool markDecodingBeforeSeek() const { return false; }
    virtual bool seekFailureChecksPastEnd() const { return false; }

    virtual const char *initErrorDetail() const { return "decode init failed"; }
    virtual const char *decodeErrorDetail() const { return "decode failed"; }
    virtual const char *seekErrorDetail() const { return "decode failed"; }
    virtual const char *reinitErrorDetail() const { return "decode failed"; }
};

// 按 codec 与包供给形态选适配器；分支顺序与旧 threadFunc 的 if 链一致。
// 返回 nullptr 表示提取器既不提供可识别的供给形态，按 decode failed 收场。
std::unique_ptr<CodecAdapter> createCodecAdapter(AudioCodecID codecId, ExtractorHelper *extractor,
                                                 DecodeSupplyObserver *observer,
                                                 const AudioSpec &sourceSpec,
                                                 std::atomic<bool> *abortFlag);
