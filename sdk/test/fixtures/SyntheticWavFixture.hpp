#pragma once

#include "SyntheticWav.hpp"
#include "TempMediaDir.hpp"
#include <ExtractorFactory.h>
#include <FileSource.h>
#include <memory>
#include <string>

/**
 * @brief 与 RealMediaFixture 同接口的合成 WAV 替身（规格 §4.3 批 2 / #360）。
 *
 * @details 构造时在系统临时目录里写一个 `music.wav`：16 kHz / 单声道 / PCM16 /
 *          25 s 方波，规格与仓库签入的 `music.wav` 对齐。这不是随意取值——
 *          `test_streaming_budget.cpp` 的重采样用例显式断言
 *          `spec.sampleRate != makeDevSpec().sampleRate`（设备 44.1 kHz），
 *          整块供给用例又要求 payload 超过 256 KB 的常驻上界，因此不能沿用
 *          批 1 的 44.1 kHz / 3 s（529 KB 但采样率相同），也不能用更短的素材。
 *
 *          `mediaDir()` / `mediaPath()` / `exists()` / `create()` 与
 *          RealMediaFixture 同语义，凡 helper 按 `mediaDir + "/" + name` 拼路径
 *          的地方都不用改。只要求「一段能解码的 WAV」的用例换掉类型声明、
 *          去掉守卫即可，判据一行不动（BadInput 的 55 例 / 400 断言基线得以保持）。
 *          需要真实容器（flac/mp3/ogg/...）的用例必须继续用 RealMediaFixture。
 *
 *          刻意不设「造不出素材就跳过」的守卫：目录里没有文件时，用例里既有的
 *          `REQUIRE`（`readWholeFile` 非空 / `facts.ok` / `create` 成功）会直接判红。
 *          造不出素材是测试自身的缺陷，不是环境能力缺口（规格 §4.1）。
 */
class SyntheticWavFixture {
public:
    // 能红变异：把下面 m_temp.write(...) 整行改成 m_wavPath.clear()
    //           → 22 个站点全部判红；还原后 670 例全绿（#360 票面 res）。
    SyntheticWavFixture()
        : m_temp(nextTag())
    {
        m_wavPath = m_temp.write("music.wav", makeToneWavBytesAt(25, 16000, 1));
    }

    const std::string &wavPath() const { return m_wavPath; }

    std::string mediaDir() const { return m_temp.dir(); }

    std::string mediaPath(const std::string &fileName) const
    {
        return m_temp.dir() + "/" + fileName;
    }

    bool exists(const std::string &fileName) const
    {
        FileSource probe(mediaPath(fileName).c_str());
        return probe.initCheck() == sdk_utils::OK;
    }

    std::unique_ptr<ExtractorHelper> create(const std::string &fileName,
                                            const std::string &extension,
                                            std::shared_ptr<FileSource> &source) const
    {
        const std::string path = mediaPath(fileName);
        source.reset(new FileSource(path.c_str()));
        if (!source || source->initCheck() != sdk_utils::OK) {
            return std::unique_ptr<ExtractorHelper>();
        }

        return std::unique_ptr<ExtractorHelper>(
            ExtractorFactory::createExtractor(source.get(), extension, true));
    }

    bool create(const std::string &fileName, const std::string &extension,
                std::shared_ptr<FileSource> &source,
                std::unique_ptr<ExtractorHelper> &extractor) const
    {
        source.reset();
        extractor = create(fileName, extension, source);
        return source && source->initCheck() == sdk_utils::OK;
    }

private:
    // 同进程内多例不共用目录：前一个用例析构时删文件，不会碰到后一个的文件。
    static std::string nextTag()
    {
        static int counter = 0;
        return "synwav_" + std::to_string(++counter);
    }

    TempMediaDir m_temp;
    std::string m_wavPath;
};
