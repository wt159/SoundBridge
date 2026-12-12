// 目录扫描的扩展名口径（执行票 #382；来源：地图 #374 裁决票 #378 的连带发现）。
//
// 判据只锁两件用户可见的事：
//   1. 扫描白名单对扩展名大小写不敏感——`.WAV` / `.Mp3` / `.FlAc` 都要进结果；
//   2. 这条放宽不改变小写扩展名的既有行为，也不把未注册扩展名或无扩展名文件放进来。
// 另加两条同源断言：工厂查询口 isSupportedExtension 与扫描共用同一个归一化口径；
// 注册表只存小写键——大小写不敏感由归一化实现，而不是靠重复注册。
//
// 注：`sdk/test/TestFileSearch.cpp` 是不在 CMake 里的手工脚本，与本文件无关。
#include "../fixtures/SyntheticAiff.hpp"
#include "../fixtures/SyntheticWav.hpp"
#include "../fixtures/TempMediaDir.hpp"
#include <ExtractorFactory.h>
#include <ExtractorHelper.hpp>
#include <FileSearch.h>
#include <FileSource.h>
#include <algorithm>
#include <doctest/doctest.h>
#include <memory>
#include <string>
#include <vector>

namespace {

// FileSearch 返回的是遍历序，不是契约；按「文件名 + 前一个分隔符」判成员。
// Windows 侧 boost 给出的是反斜杠路径，两种分隔符都要认。
bool endsWithName(const std::string &path, const std::string &name)
{
    if (path.size() < name.size() + 1) {
        return false;
    }
    const size_t at = path.size() - name.size();
    if (path.compare(at, name.size(), name) != 0) {
        return false;
    }
    return path[at - 1] == '/' || path[at - 1] == '\\';
}

bool containsName(const std::vector<std::string> &paths, const std::string &name)
{
    return std::any_of(paths.begin(), paths.end(), [&name](const std::string &path) {
        return endsWithName(path, name);
    });
}

} // namespace

TEST_SUITE("FileSearch Extension Matching")
{
    // #382 要求 1：扩展名是格式线索，不是路径比较，因此匹配不区分大小写。
    // 素材内容无意义——扫描阶段只看扩展名与「是普通文件」，探测在后续环节。
    TEST_CASE("case variants of registered extensions are collected")
    {
        TempMediaDir temp("caseExt");
        const std::vector<char> placeholder(16, 0);
        REQUIRE_FALSE(temp.write("upper.WAV", placeholder).empty());
        REQUIRE_FALSE(temp.write("mixed.Mp3", placeholder).empty());
        REQUIRE_FALSE(temp.write("weird.FlAc", placeholder).empty());
        REQUIRE_FALSE(temp.write("lower.wav", placeholder).empty());

        const std::vector<std::string> found = recursiveFileSearch(temp.dir());
        CHECK(found.size() == 4);
        CHECK(containsName(found, "upper.WAV"));
        CHECK(containsName(found, "mixed.Mp3"));
        CHECK(containsName(found, "weird.FlAc"));
        CHECK(containsName(found, "lower.wav"));
    }

    /* #518：`.aif` 与 `.aiff` 是同一种容器，但此前只注册了 `.aiff`——扫描白名单就是注册表，
       于是真实 `.aif` 在播放列表里根本不可见。这条用**真 AIFF 字节**（不是改名的别的格式）
       锁两件事：扫描收得进来、工厂选中的是 `AIFFExtractor`（16000 Hz 是这份合成素材的指纹）。 */
    TEST_CASE("an .aif file is collected and handled by the AIFF extractor")
    {
        TempMediaDir temp("caseExtAif");
        const std::vector<char> bytes = synthetic_aiff::makeToneAiffBytesAt(1, 16000, 1);
        const std::string aifPath     = temp.write("tone.aif", bytes);
        const std::string aiffPath    = temp.write("tone.aiff", bytes);
        REQUIRE_FALSE(aifPath.empty());
        REQUIRE_FALSE(aiffPath.empty());

        const std::vector<std::string> found = recursiveFileSearch(temp.dir());
        CHECK(found.size() == 2);
        CHECK(containsName(found, "tone.aif"));
        CHECK(containsName(found, "tone.aiff"));

        CHECK(ExtractorFactory::isSupportedExtension(".aif"));
        CHECK(ExtractorFactory::isSupportedExtension("AIF"));

        FileSource source(aifPath.c_str());
        REQUIRE(source.initCheck() == sdk_utils::OK);
        std::unique_ptr<ExtractorHelper> extractor(
            ExtractorFactory::createExtractor(&source, ".aif", true));
        REQUIRE_MESSAGE(extractor != nullptr, "`.aif` 没有取出提取器");
        CHECK(extractor->getAudioSpec().sampleRate == 16000);
        CHECK(extractor->getAudioSpec().numChannel == 1);
    }

    // 放宽的边界：只放宽大小写，不放进未注册扩展名，也不把无扩展名文件当音乐。
    TEST_CASE("unregistered and extension-less files stay out")
    {
        TempMediaDir temp("caseExtOut");
        const std::vector<char> placeholder(16, 0);
        REQUIRE_FALSE(temp.write("notes.txt", placeholder).empty());
        REQUIRE_FALSE(temp.write("README", placeholder).empty());
        REQUIRE_FALSE(temp.write("song.wav", placeholder).empty());

        const std::vector<std::string> found = recursiveFileSearch(temp.dir());
        CHECK(found.size() == 1);
        CHECK(containsName(found, "song.wav"));
        CHECK_FALSE(containsName(found, "notes.txt"));
        CHECK_FALSE(containsName(found, "README"));
    }

    // 同源：工厂查询口已按归一化匹配（前导点可省、大小写不敏感），注册表本身只存小写。
    // 三条一起锁住「扫描与查询不会各说各话」。
    TEST_CASE("the factory query and the registry share one normalization rule")
    {
        CHECK(ExtractorFactory::isSupportedExtension(".WAV"));
        CHECK(ExtractorFactory::isSupportedExtension("WAV"));
        CHECK(ExtractorFactory::isSupportedExtension("FlAc"));
        CHECK(ExtractorFactory::isSupportedExtension(".Mp3"));
        CHECK_FALSE(ExtractorFactory::isSupportedExtension(".XYZ"));
        CHECK_FALSE(ExtractorFactory::isSupportedExtension(""));

        const std::vector<std::string> registered = ExtractorFactory::registeredExtensions();
        CHECK(std::find(registered.begin(), registered.end(), ".wav") != registered.end());
        CHECK(std::find(registered.begin(), registered.end(), ".WAV") == registered.end());
    }

    // 端到端：大写扩展名不只要被扫描收进来，还要在工厂里选中**匹配的那个**提取器。
    // 22050 Hz / 单声道是这条素材的指纹，能把「拿到任意非空提取器」排除掉。
    TEST_CASE("an uppercase extension still selects the matching extractor")
    {
        TempMediaDir temp("caseExtProbe");
        const std::string path = temp.write("tone.WAV", makeToneWavBytesAt(1, 22050, 1));
        REQUIRE_FALSE(path.empty());

        FileSource source(path.c_str());
        REQUIRE(source.initCheck() == sdk_utils::OK);

        std::unique_ptr<ExtractorHelper> extractor(
            ExtractorFactory::createExtractor(&source, ".WAV", true));
        REQUIRE_MESSAGE(extractor != nullptr, "大写扩展名没有取出提取器");
        const AudioSpec spec = extractor->getAudioSpec();
        CHECK(spec.sampleRate == 22050);
        CHECK(spec.numChannel == 1);
    }
}
