#include "../include/soundbridge/player.h"
#include "AudioCommon.hpp"
#include "AudioDecode.h"
#include "AudioDecodeProcess.h"
#include "AudioResample.h"
#include "ErrorUtils.h"
#include "ExtractorFactory.h"
#include "FileSearch.h"
#include "FileSource.h"
#include "LogWrapper.h"
#include "MusicPlayer.h"
#include "fixtures/RealMediaFixture.hpp"
#include "fixtures/TestProcess.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace {

struct DecodeCollector : public AudioDecodeCallback {
    int frame_count = 0;
    AudioSpec last_spec;

    void onAudioDecodeCallback(AudioDecodeSpec &out) override
    {
        ++frame_count;
        last_spec = out.spec;
    }
};

struct LegacyPlayerProbe : public sdk::MusicPlayerListener {
    std::atomic<int> error_count { 0 };
    std::atomic<int> state_change_count { 0 };
    std::mutex mutex;
    std::string last_trace_id;

    void onMusicPlayerStateChanged(sdk::MusicPlayerState) override
    {
        state_change_count.fetch_add(1);
    }
    void onMusicPlayerListCurrentIndexChanged(int) override { }
    void onMusicPlayerDurationChanged(uint64_t) override { }
    void onMusicPlayerPositionChanged(uint64_t) override { }
    void onMusicPlayerMusicListChanged(std::list<sdk::MusicIndex>) override { }
    void onMusicPlayerError(sdk::ErrorCode, const std::string &, int, const std::string &,
                            const std::string &traceId) override
    {
        error_count.fetch_add(1);
        std::lock_guard<std::mutex> lock(mutex);
        last_trace_id = traceId;
    }
};

struct PublicPlayerProbe : public soundbridge::PlayerCallbacks {
    std::atomic<int> error_count { 0 };
    std::atomic<int> track_changed_count { 0 };
    std::atomic<int> last_track_index { -1 };
    // #72：回调层断言的数据源。以前 state / duration / position 三个回调都是空实现，
    // 「facade 有没有正确转发」这件事根本没有证据可查。
    std::atomic<int> state_change_count { 0 };
    std::atomic<int> position_samples { 0 };
    std::atomic<int> duration_count { 0 };
    std::atomic<int> playlist_change_count { 0 };
    std::atomic<uint64_t> last_position { 0 };
    std::atomic<uint64_t> last_duration { 0 };
    mutable std::mutex mutex;
    std::string last_trace_id;
    std::map<int, std::string> track_names;
    std::vector<soundbridge::PlayerState> state_sequence;

    void onStateChanged(soundbridge::PlayerState state) override
    {
        state_change_count.fetch_add(1);
        std::lock_guard<std::mutex> lock(mutex);
        state_sequence.push_back(state);
    }
    void onTrackChanged(int index) override
    {
        track_changed_count.fetch_add(1);
        last_track_index.store(index);
    }
    void onDurationChanged(uint64_t durationMs) override
    {
        duration_count.fetch_add(1);
        last_duration.store(durationMs);
    }
    void onPositionChanged(uint64_t positionMs) override
    {
        position_samples.fetch_add(1);
        last_position.store(positionMs);
    }
    void onPlaylistChanged(const std::list<soundbridge::TrackInfo> &tracks) override
    {
        playlist_change_count.fetch_add(1);
        std::lock_guard<std::mutex> lock(mutex);
        track_names.clear();
        for (const auto &track : tracks) {
            track_names[track.index] = track.name;
        }
    }
    void onError(soundbridge::ErrorCode, const std::string &, int, const std::string &,
                 const std::string &traceId) override
    {
        error_count.fetch_add(1);
        std::lock_guard<std::mutex> lock(mutex);
        last_trace_id = traceId;
    }

    std::vector<soundbridge::PlayerState> stateSequence() const
    {
        std::lock_guard<std::mutex> lock(mutex);
        return state_sequence;
    }

    std::map<int, std::string> playlistSnapshot() const
    {
        std::lock_guard<std::mutex> lock(mutex);
        return track_names;
    }
};

bool check(bool condition, const char *message)
{
    if (!condition) {
        std::printf("[FAIL] %s\n", message);
        return false;
    }
    std::printf("[PASS] %s\n", message);
    return true;
}

bool init_logger()
{
    std::string log_file  = "sdk_test_suite_" + std::to_string(sb_test::processId());
    std::string log_dir   = "./log";
    constexpr int k5MB    = 5 * 1024 * 1024;
    constexpr int k5Files = 5;
    sb_test::prepareLogDir(log_dir); // 建目录 + 回收陈旧日志（#387）
    LogWrapper::getInstanceInitialize(log_dir, log_file, k5MB, k5Files);
    LOG_INFO("TestSdkSuite", "logger initialized");
    return check(LogWrapper::getInstance() != nullptr, "LogWrapper init");
}

template <typename Predicate> bool wait_for_condition(Predicate predicate, int timeout_ms)
{
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
    while (std::chrono::steady_clock::now() < deadline) {
        if (predicate()) {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return predicate();
}

bool test_audio_common()
{
    bool ok  = true;
    ok      &= check(getAudioFormatByBitPreSample(16) == AudioFormatS16, "Audio format map 16bit");
    ok      &= check(getAudioFormatByBitPreSample(32) == AudioFormatS32, "Audio format map 32bit");
    ok      &= check(getBytePreSampleByAudioFormat(AudioFormatFLT32) == 4,
                     "Audio bytes per sample (float)");
    ok      &= check(getBytePreSampleByAudioFormat(AudioFormatDBL64) == 8,
                     "Audio bytes per sample (double)");
    return ok;
}

bool test_file_search()
{
    std::vector<std::string> files = recursiveFileSearch(".");
    bool has_wav                   = false;
    bool has_aac                   = false;
    for (const auto &path : files) {
        if (path.find("music.wav") != std::string::npos) {
            has_wav = true;
        }
        if (path.find("6-48000_fltp_1.aac") != std::string::npos) {
            has_aac = true;
        }
    }

    bool ok  = true;
    ok      &= check(!files.empty(), "FileSearch found media files");
    ok      &= check(has_wav, "FileSearch found music.wav");
    ok      &= check(has_aac, "FileSearch found sample aac");
    return ok;
}

bool test_resample()
{
    std::ifstream in("./1-44100_s16le_2.pcm", std::ios::binary);
    if (!check(in.is_open(), "Open resample input pcm")) {
        return false;
    }

    AudioSpec in_spec;
    in_spec.sampleRate     = 44100;
    in_spec.numChannel     = 2;
    in_spec.format         = AudioFormatS16;
    in_spec.samples        = 1024;
    in_spec.bitsPerSample  = 16;
    in_spec.bytesPerSample = 2;

    AudioSpec out_spec;
    out_spec.sampleRate     = 48000;
    out_spec.numChannel     = 1;
    out_spec.format         = AudioFormatFLT32;
    out_spec.samples        = 1024 * 48000 / 44100;
    out_spec.bitsPerSample  = 32;
    out_spec.bytesPerSample = 4;

    AudioResample resample;
    resample.init(in_spec, out_spec);
    if (!check(resample.initCheck() == sdk_utils::OK, "AudioResample initCheck")) {
        return false;
    }

    const size_t in_block
        = static_cast<size_t>(in_spec.samples) * in_spec.numChannel * in_spec.bytesPerSample;
    std::vector<char> in_buf(in_block);
    std::vector<char> out_buf(in_block * 4);

    size_t out_len = out_buf.size(); // 传递输出缓冲区大小
    in.read(in_buf.data(), static_cast<std::streamsize>(in_buf.size()));
    size_t got = static_cast<size_t>(in.gcount());
    if (!check(got > 0, "Read resample input bytes")) {
        return false;
    }

    int ret  = resample.resample(in_buf.data(), got, out_buf.data(), &out_len);
    bool ok  = true;
    ok      &= check(ret == 0, "AudioResample resample return code");
    ok      &= check(out_len > 0, "AudioResample output size > 0");
    return ok;
}

bool test_decode()
{
    std::ifstream in("./6-48000_fltp_1.aac", std::ios::binary);
    if (!check(in.is_open(), "Open decode input aac")) {
        return false;
    }

    std::vector<char> data((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (!check(!data.empty(), "Read decode input bytes")) {
        return false;
    }

    DecodeCollector collector;
    AudioDecode decode(AUDIO_CODEC_ID_AAC, &collector);

    bool ok  = true;
    ok      &= check(decode.initCheck() == sdk_utils::OK, "AudioDecode initCheck");
    if (!ok) {
        return false;
    }

    int ret  = decode.decode(data.data(), static_cast<ssize_t>(data.size()));
    ok      &= check(ret == 0, "AudioDecode decode return code");
    ok      &= check(collector.frame_count > 0, "AudioDecode callback frame count");
    ok      &= check(collector.last_spec.sampleRate > 0, "AudioDecode sample rate parsed");
    ok      &= check(collector.last_spec.numChannel > 0, "AudioDecode channels parsed");
    ok      &= check(collector.last_spec.bytesPerSample > 0, "AudioDecode bytes/sample parsed");
    return ok;
}

std::string get_env_or_default(const char *name, const std::string &fallback)
{
    const char *val = std::getenv(name);
    if (val && val[0] != '\0') {
        return std::string(val);
    }
    return fallback;
}

int get_env_int(const char *name, int fallback)
{
    const char *val = std::getenv(name);
    if (!val || val[0] == '\0') {
        return fallback;
    }
    return std::atoi(val);
}

std::string lower_ext(std::string ext)
{
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) {
        if (c >= 'A' && c <= 'Z') {
            return static_cast<char>(c - 'A' + 'a');
        }
        return static_cast<char>(c);
    });
    return ext;
}

std::string normalize_ext_filter(const std::string &raw)
{
    if (raw.empty()) {
        return std::string();
    }
    std::string out = lower_ext(raw);
    if (out[0] != '.') {
        out = "." + out;
    }
    return out;
}

bool test_media_smoke()
{
    std::string media_dir = get_env_or_default("SB_MEDIA_DIR", "../../music");
    int limit             = get_env_int("SB_MEDIA_LIMIT", 0);
    std::string filter    = normalize_ext_filter(get_env_or_default("SB_MEDIA_FILTER", ""));
    std::vector<std::string> files = recursiveFileSearch(media_dir);
    if (!check(!files.empty(), "MediaSmoke found media files")) {
        return false;
    }
    std::sort(files.begin(), files.end());

    bool ok   = true;
    int count = 0;
    struct FailItem {
        std::string path;
        std::string stage;
    };
    std::vector<FailItem> fails;
    for (const auto &path : files) {
        std::string ext;
        size_t dot = path.rfind('.');
        if (dot != std::string::npos) {
            ext = path.substr(dot);
        }
        ext = lower_ext(ext);
        if (!filter.empty() && ext != filter) {
            continue;
        }
        if (limit > 0 && count >= limit) {
            break;
        }
        count++;

        std::shared_ptr<FileSource> source(new FileSource(path.c_str()));
        if (!check(source && source->initCheck() == sdk_utils::OK,
                   ("MediaSmoke open file " + path).c_str())) {
            fails.push_back({ path, "open" });
            ok = false;
            continue;
        }

        std::unique_ptr<ExtractorHelper> extractor(
            ExtractorFactory::createExtractor(source.get(), ext, true));
        if (!check(extractor != nullptr, ("MediaSmoke extractor " + path).c_str())) {
            fails.push_back({ path, "extractor" });
            ok = false;
            continue;
        }
        if (!check(extractor->initCheck() == sdk_utils::OK,
                   ("MediaSmoke extractor init " + path).c_str())) {
            fails.push_back({ path, "extractor_init" });
            ok = false;
            continue;
        }

        std::shared_ptr<AudioDecodeProcess> decode(new AudioDecodeProcess(extractor.get()));
        if (!check(decode && decode->initCheck() == sdk_utils::OK,
                   ("MediaSmoke decode init " + path).c_str())) {
            AudioSpec spec                    = extractor->getAudioSpec();
            AudioBuffer::AudioBufferPtr extra = extractor->getCodecExtraData();
            std::printf("DecodeInit info: codec=%#x, sr=%d, ch=%d, bits=%d, bitrate=%d, "
                        "blockAlign=%d, extra=%zu\n",
                        extractor->getAudioCodecID(), spec.sampleRate, spec.numChannel,
                        spec.bitsPerSample, extractor->getBitRate(), extractor->getBlockAlign(),
                        extra ? extra->size() : 0);
            fails.push_back({ path, "decode_init" });
            ok = false;
            continue;
        }

        AudioBuffer::AudioBufferPtr out = decode->getDecodeBuffer();
        if (!check(out != nullptr && out->size() > 0,
                   ("MediaSmoke decoded bytes " + path).c_str())) {
            fails.push_back({ path, "decoded_bytes" });
            ok = false;
            continue;
        }
    }

    std::printf("MediaSmoke decoded files: %d (filter=%s)\n", count,
                filter.empty() ? "<none>" : filter.c_str());
    if (!fails.empty()) {
        std::printf("MediaSmoke failures: %zu\n", fails.size());
        for (const auto &f : fails) {
            std::printf("FAIL: %s | stage=%s\n", f.path.c_str(), f.stage.c_str());
        }
    }
    return ok;
}

bool test_player_api()
{
    bool ok = true;

    {
        std::string log_dir = "./log";
        LegacyPlayerProbe probe;
        sdk::MusicPlayer player(static_cast<sdk::MusicPlayerListener *>(&probe), log_dir);
        ok &= check(player.playbackMode() == sdk::MusicPlaybackMode::Sequential,
                    "MusicPlayer default playback mode is sequential");
        player.setPlaybackMode(sdk::MusicPlaybackMode::CurrentItemOnce);
        ok &= check(player.playbackMode() == sdk::MusicPlaybackMode::CurrentItemOnce,
                    "MusicPlayer stores single once playback mode");
        player.setPlaybackMode(sdk::MusicPlaybackMode::CurrentItemInLoop);
        ok &= check(player.playbackMode() == sdk::MusicPlaybackMode::CurrentItemInLoop,
                    "MusicPlayer stores single loop playback mode");
        player.setPlaybackMode(sdk::MusicPlaybackMode::Random);
        ok &= check(player.playbackMode() == sdk::MusicPlaybackMode::Random,
                    "MusicPlayer stores random playback mode");
        player.play();
        ok &= check(wait_for_condition([&probe]() { return probe.error_count.load() > 0; }, 3000),
                    "MusicPlayer reports error when playing without current track");
        std::string traceId;
        {
            std::lock_guard<std::mutex> lock(probe.mutex);
            traceId = probe.last_trace_id;
        }
        ok &= check(!traceId.empty(), "MusicPlayer error callback includes trace id");
    }

    {
        PublicPlayerProbe probe;
        soundbridge::PlayerConfig config;
        config.logDirectory = "./log";
        soundbridge::Player player(static_cast<soundbridge::PlayerCallbacks *>(&probe), config);
        ok &= check(player.playbackMode() == soundbridge::PlaybackMode::Sequential,
                    "Public Player default playback mode is sequential");
        player.setPlaybackMode(soundbridge::PlaybackMode::SingleOnce);
        ok &= check(player.playbackMode() == soundbridge::PlaybackMode::SingleOnce,
                    "Public Player stores single once playback mode");
        player.setPlaybackMode(soundbridge::PlaybackMode::SingleLoop);
        ok &= check(player.playbackMode() == soundbridge::PlaybackMode::SingleLoop,
                    "Public Player stores single loop playback mode");
        player.setPlaybackMode(soundbridge::PlaybackMode::Random);
        ok &= check(player.playbackMode() == soundbridge::PlaybackMode::Random,
                    "Public Player stores random playback mode");
        player.play();
        ok &= check(wait_for_condition([&probe]() { return probe.error_count.load() > 0; }, 3000),
                    "Public Player forwards error callback without current track");
        std::string traceId;
        {
            std::lock_guard<std::mutex> lock(probe.mutex);
            traceId = probe.last_trace_id;
        }
        ok &= check(!traceId.empty(), "Public Player error callback includes trace id");

        RealMediaFixture fixture;
        std::string mediaDir = fixture.mediaDir();
        player.addMusicDirectory(mediaDir);
        ok &= check(wait_for_condition([&player]() { return player.trackCount() > 0; }, 3000),
                    "Public Player loads tracks through facade");
        ok &= check(
            wait_for_condition([&player]() { return !player.currentTrackName().empty(); }, 3000),
            "Public Player exposes current track name from core");
        ok &= check(wait_for_condition([&player]() { return player.duration() > 0; }, 3000),
                    "Public Player exposes current duration from core");
        ok &= check(player.position() == 0, "Public Player initial position stays at zero");

        if (player.trackCount() > 1) {
            player.setCurrentTrack(1);
            ok &= check(
                wait_for_condition([&probe]() { return probe.last_track_index.load() == 1; }, 3000),
                "Public Player reports track switch through public callbacks");
            ok &= check(wait_for_condition(
                            [&player, &probe]() {
                                std::lock_guard<std::mutex> lock(probe.mutex);
                                auto iter = probe.track_names.find(1);
                                return iter != probe.track_names.end() && !iter->second.empty()
                                    && player.currentTrackName() == iter->second;
                            },
                            3000),
                        "Public Player current track name matches callback playlist after switch");
            ok &= check(wait_for_condition([&player]() { return player.duration() > 0; }, 3000),
                        "Public Player keeps duration available after track switch");
            ok &= check(player.position() == 0, "Public Player resets position after track switch");

            // 契约 §4.5：两条命令都经公开层到达列表回调，不退化成「app 自持顺序」。
            const int countBeforeOrder    = player.trackCount();
            const int playlistBeforeOrder = probe.playlist_change_count.load();
            player.moveTrack(0, countBeforeOrder - 1);
            std::vector<int> reversedOrder;
            reversedOrder.reserve(static_cast<size_t>(countBeforeOrder));
            for (int i = countBeforeOrder - 1; i >= 0; --i) {
                reversedOrder.push_back(i);
            }
            player.setPlaylistOrder(reversedOrder);
            ok &= check(wait_for_condition(
                            [&probe, playlistBeforeOrder]() {
                                return probe.playlist_change_count.load()
                                    >= playlistBeforeOrder + 2;
                            },
                            3000),
                        "Public Player forwards moveTrack and setPlaylistOrder");
            ok &= check(player.trackCount() == countBeforeOrder,
                        "Public Player keeps the track count across reorder commands");

            // 契约 §4.5 / `UI-L20` 的 SDK 半边：入参被结构性收窄为「现有下标的排列」。
            // 非法排列必须原地静默丢弃（零回调、列表与当前曲目都不动）；合法排列恰一次
            // `onPlaylistChanged`，当前下标因此变化时补一次 `onTrackChanged`（PL 在前），
            // 播放状态与位置不回零。
            {
                // 从已知下标出发：reverse 后 0 一定落到 count-1，TC 的期望值可算成 1。
                player.setCurrentTrack(0);
                ok &= check(wait_for_condition(
                                [&probe]() { return probe.last_track_index.load() == 0; }, 3000),
                            "Public Player settles on track 0 before the order contract probe");

                const int count                            = player.trackCount();
                const int playlistBase                     = probe.playlist_change_count.load();
                const int trackBase                        = probe.track_changed_count.load();
                const soundbridge::PlayerState stateBefore = player.state();
                const uint64_t positionBefore              = player.position();

                std::vector<int> tooShort; // 长度不符
                for (int i = 0; i + 1 < count; ++i) {
                    tooShort.push_back(i);
                }
                std::vector<int> outOfRange; // 越界：末位替换成 count
                for (int i = 0; i < count; ++i) {
                    outOfRange.push_back(i == count - 1 ? count : i);
                }
                std::vector<int> duplicated; // 重复下标：末位替换成 0
                for (int i = 0; i < count; ++i) {
                    duplicated.push_back(i == count - 1 ? 0 : i);
                }
                player.setPlaylistOrder(tooShort);
                player.setPlaylistOrder(outOfRange);
                player.setPlaylistOrder(duplicated);
                // 零回调的强判据在下一段：三条非法命令与那条合法命令排在同一条 FIFO
                // 队列上，合法命令的第一次回调到达即证明三条都已处理完；这里先取一次
                // 静默窗口的读数。
                std::this_thread::sleep_for(std::chrono::milliseconds(150));
                ok &= check(probe.playlist_change_count.load() == playlistBase
                                && probe.track_changed_count.load() == trackBase,
                            "Public Player drops non-permutation orders without callbacks");
                ok &= check(
                    player.trackCount() == count && probe.last_track_index.load() == 0,
                    "Public Player keeps the list and the current track after a dropped order");

                std::vector<int> reversed; // 合法排列
                for (int i = count - 1; i >= 0; --i) {
                    reversed.push_back(i);
                }
                /* 按位置记下当前名单：一次整序之后逐位比对，可以同时证「合法排列整条生效」
                   与「三条非法命令没有部分生效」——只要有一条被半途接受，逐位就对不上。 */
                std::vector<std::string> namesBefore(static_cast<size_t>(count));
                {
                    std::lock_guard<std::mutex> lock(probe.mutex);
                    for (int i = 0; i < count; ++i) {
                        const auto iter = probe.track_names.find(i);
                        namesBefore[static_cast<size_t>(i)]
                            = iter == probe.track_names.end() ? std::string() : iter->second;
                    }
                }
                player.setPlaylistOrder(reversed);
                ok &= check(wait_for_condition(
                                [&probe, playlistBase]() {
                                    return probe.playlist_change_count.load() == playlistBase + 1;
                                },
                                3000),
                            "Public Player publishes exactly one playlist callback per order");
                ok &= check(wait_for_condition(
                                [&probe, trackBase]() {
                                    return probe.track_changed_count.load() == trackBase + 1;
                                },
                                3000),
                            "Public Player supplies one track callback when the index moves");
                ok &= check(probe.last_track_index.load() == count - 1,
                            "Public Player remaps the current index through the new order");
                // 观测窗：多等一拍再核一次「没有第二次」——「恰一次」的真正判据。
                std::this_thread::sleep_for(std::chrono::milliseconds(250));
                ok &= check(probe.playlist_change_count.load() == playlistBase + 1
                                && probe.track_changed_count.load() == trackBase + 1,
                            "Public Player does not repeat callbacks after a single order");
                ok &= check(player.state() == stateBefore && player.position() == positionBefore,
                            "Public Player keeps playback state and position across an order");
                ok &= check(player.trackCount() == count,
                            "Public Player keeps the track count across a legal order");
                bool orderApplied = true;
                {
                    std::lock_guard<std::mutex> lock(probe.mutex);
                    for (int i = 0; i < count; ++i) {
                        const auto iter = probe.track_names.find(i);
                        const std::string expected
                            = namesBefore[static_cast<size_t>(count - 1 - i)];
                        if (iter == probe.track_names.end() || iter->second != expected) {
                            orderApplied = false;
                        }
                    }
                }
                ok &= check(orderApplied,
                            "Public Player applies the whole order, nothing from the dropped ones");
            }
        }
    }

    // #72 / P0-3：公开层必须把 position / duration 回调真正转发出来，而不是只有 getter。
    {
        PublicPlayerProbe probe;
        soundbridge::PlayerConfig config;
        config.logDirectory = "./log";
        soundbridge::Player player(static_cast<soundbridge::PlayerCallbacks *>(&probe), config);

        RealMediaFixture fixture;
        player.addMusicDirectory(fixture.mediaDir());
        ok &= check(wait_for_condition([&player]() { return player.trackCount() > 0; }, 5000),
                    "Public Player loads tracks for the callback probe");
        ok &= check(
            wait_for_condition([&probe]() { return probe.duration_count.load() > 0; }, 3000),
            "Public Player forwards onDurationChanged");
        ok &= check(wait_for_condition([&player]() { return player.duration() > 0; }, 3000),
                    "Public Player duration is readable after the callback");

        player.play();
        ok &= check(
            wait_for_condition(
                [&player]() { return player.state() == soundbridge::PlayerState::Playing; }, 3000),
            "Public Player enters Playing through the public API");
        ok &= check(
            wait_for_condition([&probe]() { return probe.position_samples.load() >= 2; }, 3000),
            "Public Player emits at least two position callbacks");
        std::this_thread::sleep_for(std::chrono::milliseconds(1200));

        const uint64_t callbackPosition  = probe.last_position.load();
        const uint64_t apiPosition       = player.position();
        ok                              &= check(probe.position_samples.load() >= 2,
                                                 "Public Player keeps reporting position during real playback");
        ok                              &= check(callbackPosition > 0,
                                                 "Public Player position callback carries a positive value");
        ok                              &= check(probe.duration_count.load() == 1,
                                                 "Public Player reports duration exactly once per track");
        ok                              &= check(probe.last_duration.load() == player.duration(),
                                                 "Public Player duration callback matches the duration getter");
        ok &= check(apiPosition >= callbackPosition && apiPosition - callbackPosition <= 50,
                    "Public Player position getter agrees with the position callback");
        player.stop();
        ok &= check(
            wait_for_condition(
                [&player]() { return player.state() == soundbridge::PlayerState::Stopped; }, 3000),
            "Public Player stops after the callback probe");
    }

    // #72 / P2-11：状态回调序列 play -> pause -> play -> stop 里，相邻状态不许重复。
    {
        PublicPlayerProbe probe;
        soundbridge::PlayerConfig config;
        config.logDirectory = "./log";
        soundbridge::Player player(static_cast<soundbridge::PlayerCallbacks *>(&probe), config);

        RealMediaFixture fixture;
        player.addMusicDirectory(fixture.mediaDir());
        ok &= check(wait_for_condition([&player]() { return player.trackCount() > 0; }, 5000),
                    "Public Player loads tracks for the state sequence probe");
        ok &= check(wait_for_condition([&player]() { return player.duration() > 0; }, 3000),
                    "Public Player exposes duration for the state sequence probe");

        player.play();
        ok &= check(
            wait_for_condition(
                [&player]() { return player.state() == soundbridge::PlayerState::Playing; }, 3000),
            "state sequence: play reaches Playing");
        player.pause();
        ok &= check(
            wait_for_condition(
                [&player]() { return player.state() == soundbridge::PlayerState::Paused; }, 3000),
            "state sequence: pause reaches Paused");
        player.play();
        ok &= check(
            wait_for_condition(
                [&player]() { return player.state() == soundbridge::PlayerState::Playing; }, 3000),
            "state sequence: resume reaches Playing");
        player.stop();
        ok &= check(
            wait_for_condition(
                [&player]() { return player.state() == soundbridge::PlayerState::Stopped; }, 3000),
            "state sequence: stop reaches Stopped");

        const std::vector<soundbridge::PlayerState> states = probe.stateSequence();
        ok &= check(!states.empty(), "Public Player records state callbacks");
        ok &= check(!states.empty() && states.front() == soundbridge::PlayerState::Playing,
                    "state sequence starts with Playing");
        ok &= check(!states.empty() && states.back() == soundbridge::PlayerState::Stopped,
                    "state sequence ends with Stopped");
        bool adjacentDuplicate = false;
        for (size_t i = 1; i < states.size(); ++i) {
            if (states[i] == states[i - 1]) {
                adjacentDuplicate = true;
            }
        }
        ok &= check(!adjacentDuplicate, "state sequence has no duplicate adjacent states");
    }

    // #72 / P2-12：addMusicDir 之后的 onPlaylistChanged 必须覆盖全部曲目，索引 0..n-1 连续。
    {
        PublicPlayerProbe probe;
        soundbridge::PlayerConfig config;
        config.logDirectory = "./log";
        soundbridge::Player player(static_cast<soundbridge::PlayerCallbacks *>(&probe), config);

        RealMediaFixture fixture;
        player.addMusicDirectory(fixture.mediaDir());
        ok &= check(wait_for_condition([&player]() { return player.trackCount() > 0; }, 5000),
                    "Public Player loads tracks for the playlist callback probe");
        ok &= check(
            wait_for_condition([&probe]() { return probe.playlist_change_count.load() > 0; }, 3000),
            "Public Player forwards onPlaylistChanged");
        ok &= check(wait_for_condition(
                        [&probe, &player]() {
                            std::lock_guard<std::mutex> lock(probe.mutex);
                            return static_cast<int>(probe.track_names.size())
                                == player.trackCount();
                        },
                        5000),
                    "playlist callback carries every loaded track");

        const int trackCount                            = player.trackCount();
        const std::map<int, std::string> playlistTracks = probe.playlistSnapshot();
        ok                &= check(static_cast<int>(playlistTracks.size()) == trackCount,
                                   "playlist callback size matches trackCount");
        bool consecutive   = true;
        int expectedIndex  = 0;
        for (std::map<int, std::string>::const_iterator it = playlistTracks.begin();
             it != playlistTracks.end(); ++it) {
            if (it->first != expectedIndex) {
                consecutive = false;
            }
            ++expectedIndex;
        }
        ok &= check(consecutive, "playlist callback indices are 0..n-1 consecutive");
    }

    return ok;
}

bool test_extractor_single(const char *ext, const char *filename)
{
    printf("  test_extractor_single: START\n");
    fflush(stdout);

    RealMediaFixture fixture;
    std::string path = fixture.mediaPath(filename);
    printf("  test_extractor_single: path=%s\n", path.c_str());
    fflush(stdout);

    printf("  test_extractor_single: creating FileSource\n");
    fflush(stdout);
    std::shared_ptr<FileSource> src;
    std::unique_ptr<ExtractorHelper> extHelper = fixture.create(filename, ext, src);
    printf("  test_extractor_single: FileSource created, initCheck=%d\n",
           src ? src->initCheck() : sdk_utils::NAME_NOT_FOUND);
    fflush(stdout);

    // 能红变异：RealMediaFixture::create 3 参版 → 对指定文件返回空 ExtractorHelper（open 判据红）
    if (!src || src->initCheck() != sdk_utils::OK || !extHelper) {
        const std::string msg = std::string(ext) + " source/extractor open";
        return check(false, msg.c_str());
    }
    printf("  test_extractor_single: extractor created\n");
    fflush(stdout);

    // 能红变异：initCheck 判据 → 加 std::strcmp(ext, ".flac") != 0 &&（.flac initCheck 红）
    const std::string initMsg = std::string(ext) + " initCheck";
    bool ok                   = check(extHelper->initCheck() == sdk_utils::OK, initMsg.c_str());
    printf("  %s initCheck: %s\n", ext, ok ? "OK" : "FAIL");
    fflush(stdout);

    if (ok) {
        AudioSpec s = extHelper->getAudioSpec();
        printf("  sampleRate: %d, numChannel: %d, durationMs: %zu\n", s.sampleRate, s.numChannel,
               s.durationMs);
        // 能红变异：ExtractorHelper::getAudioSpec → sampleRate / numChannel / durationMs 任一置 0
        const std::string extName(ext);
        ok &= check(s.sampleRate > 0, (extName + " sampleRate > 0").c_str());
        ok &= check(s.numChannel > 0, (extName + " numChannel > 0").c_str());
        ok &= check(s.durationMs > 0, (extName + " durationMs > 0").c_str());
    }

    printf("  about to destroy extractor...\n");
    fflush(stdout);
    extHelper.reset();
    printf("  extractor destroyed\n");
    fflush(stdout);

    printf("  about to destroy FileSource...\n");
    fflush(stdout);
    src.reset();
    printf("  FileSource destroyed\n");
    fflush(stdout);

    printf("  %s completed\n", ext);
    fflush(stdout);
    return ok;
}

bool test_extractor_isolated()
{
    printf("\n=== Testing extractors one by one ===\n");
    fflush(stdout);

    printf("\n1. Testing WAV...\n");
    fflush(stdout);
    bool ok = test_extractor_single(".wav", "music.wav");
    printf("   WAV done, ok=%d\n", ok);

    printf("\n2. Testing AIFF...\n");
    ok &= test_extractor_single(".aiff", "俱乐部音乐循环-Freesound.aiff");
    printf("   AIFF done, ok=%d\n", ok);

    printf("\n3. Testing FLAC...\n");
    ok &= test_extractor_single(".flac", "小镇姑娘-陶喆.flac");
    printf("   FLAC done, ok=%d\n", ok);

    printf("\n4. Testing MP3...\n");
    ok &= test_extractor_single(".mp3", "消愁-毛不易.320.mp3");
    printf("   MP3 done, ok=%d\n", ok);

    printf("\n5. Testing OGG...\n");
    ok &= test_extractor_single(".ogg", "Ringtones-耳聆网.ogg");
    printf("   OGG done, ok=%d\n", ok);

    printf("\n6. Testing AAC...\n");
    ok &= test_extractor_single(".aac", "48000_fltp_1.aac");
    printf("   AAC done, ok=%d\n", ok);

    printf("\n7. Testing M4A...\n");
    ok &= test_extractor_single(".m4a", "摇滚乐_Freesound.m4a");
    printf("   M4A done, ok=%d\n", ok);

    printf("\n8. Testing ASF...\n");
    ok &= test_extractor_single(".asf", "萨克斯机.asf");
    printf("   ASF done, ok=%d\n", ok);

    printf("\n9. Testing APE...\n");
    ok &= test_extractor_single(".ape", "music-ape.ape");
    printf("   APE done, ok=%d\n", ok);

    printf("\n10. Testing MKV...\n");
    ok &= test_extractor_single(".mkv", "music-mkv.mkv");
    printf("   MKV done, ok=%d\n", ok);

    printf("\n11. Testing WMA...\n");
    ok &= test_extractor_single(".wma", "十七岁-陶喆.96.wma");
    printf("   WMA done, ok=%d\n", ok);

    printf("\n12. Testing AMR...\n");
    // #527：改指真 AMR-NB。此前指向 `小镇姑娘-陶喆.96.amr`，那份素材实际是 ASF/WMA 改名，
    // 在 `.amr` 未注册的年代靠内容嗅探落到 ASFExtractor，测的不是 AMR。
    ok &= test_extractor_single(".amr", "music-amr.amr");
    printf("   AMR done, ok=%d\n", ok);

    printf("\n=== All isolated tests done ===\n\n");
    return ok;
}

bool test_extractor_spec()
{
    // 能红变异：RealMediaFixture::create 4 参版 → ".flac" 返回 false（flac opened/initCheck 红）
    // 能红变异：AAC 块 AudioSpec s → 插入 s.bitsPerSample = 8;（aac bitsPerSample 断言红）
    bool ok = true;
    RealMediaFixture fixture;

    // WAV
    {
        std::shared_ptr<FileSource> src;
        std::unique_ptr<ExtractorHelper> ext;
        bool opened  = fixture.create("music.wav", ".wav", src, ext);
        ok          &= check(opened && ext != nullptr, "ExtractorSpec wav source/extractor opened");
        ok &= check(ext && ext->initCheck() == sdk_utils::OK, "ExtractorSpec wav initCheck");
        if (opened && ext && ext->initCheck() == sdk_utils::OK) {
            AudioSpec s  = ext->getAudioSpec();
            ok          &= check(s.sampleRate > 0, "ExtractorSpec wav sampleRate");
            ok          &= check(s.numChannel > 0, "ExtractorSpec wav numChannel");
            ok          &= check(s.bitsPerSample > 0, "ExtractorSpec wav bitsPerSample");
            ok          &= check(s.format != AudioFormatUnknown, "ExtractorSpec wav format");
            ok          &= check(s.durationMs > 0, "ExtractorSpec wav durationMs");
        }
    }

    // AIFF
    {
        std::shared_ptr<FileSource> src;
        std::unique_ptr<ExtractorHelper> ext;
        bool opened = fixture.create("\xe4\xbf\xb1\xe4\xb9\x90\xe9\x83\xa8\xe9\x9f\xb3\xe4\xb9"
                                     "\x90\xe5\xbe\xaa\xe7\x8e\xaf-Freesound.aiff",
                                     ".aiff", src, ext);
        ok &= check(opened && ext != nullptr, "ExtractorSpec aiff source/extractor opened");
        ok &= check(ext && ext->initCheck() == sdk_utils::OK, "ExtractorSpec aiff initCheck");
        if (opened && ext && ext->initCheck() == sdk_utils::OK) {
            AudioSpec s  = ext->getAudioSpec();
            ok          &= check(s.sampleRate > 0, "ExtractorSpec aiff sampleRate");
            ok          &= check(s.numChannel > 0, "ExtractorSpec aiff numChannel");
            ok          &= check(s.bitsPerSample > 0, "ExtractorSpec aiff bitsPerSample");
            ok          &= check(s.format != AudioFormatUnknown, "ExtractorSpec aiff format");
            ok          &= check(s.durationMs > 0, "ExtractorSpec aiff durationMs");
        }
    }

    // FLAC
    {
        std::shared_ptr<FileSource> src;
        std::unique_ptr<ExtractorHelper> ext;
        bool opened = fixture.create(
            "\xe5\xb0\x8f\xe9\x95\x87\xe5\xa7\x91\xe5\xa8\x98-\xe9\x99\xb6\xe5\x96\x86.flac",
            ".flac", src, ext);
        ok &= check(opened && ext != nullptr, "ExtractorSpec flac source/extractor opened");
        ok &= check(ext && ext->initCheck() == sdk_utils::OK, "ExtractorSpec flac initCheck");
        if (opened && ext && ext->initCheck() == sdk_utils::OK) {
            AudioSpec s  = ext->getAudioSpec();
            ok          &= check(s.sampleRate > 0, "ExtractorSpec flac sampleRate");
            ok          &= check(s.numChannel > 0, "ExtractorSpec flac numChannel");
            ok          &= check(s.bitsPerSample > 0, "ExtractorSpec flac bitsPerSample");
            ok          &= check(s.format != AudioFormatUnknown, "ExtractorSpec flac format");
            ok          &= check(s.durationMs > 0, "ExtractorSpec flac durationMs");
        }
    }

    // MP3
    {
        std::shared_ptr<FileSource> src;
        std::unique_ptr<ExtractorHelper> ext;
        bool opened = fixture.create(
            "\xe6\xb6\x88\xe6\x84\x81-\xe6\xaf\x9b\xe4\xb8\x8d\xe6\x98\x93.320.mp3", ".mp3", src,
            ext);
        ok &= check(opened && ext != nullptr, "ExtractorSpec mp3 source/extractor opened");
        ok &= check(ext && ext->initCheck() == sdk_utils::OK, "ExtractorSpec mp3 initCheck");
        if (opened && ext && ext->initCheck() == sdk_utils::OK) {
            AudioSpec spec  = ext->getAudioSpec();
            ok             &= check(spec.sampleRate > 0, "ExtractorSpec mp3 sampleRate");
            ok             &= check(spec.numChannel > 0, "ExtractorSpec mp3 numChannel");
            ok             &= check(spec.durationMs > 0, "ExtractorSpec mp3 durationMs");
            // MP3 is lossy: bitsPerSample/format not asserted
        }
    }

    // OGG
    {
        std::shared_ptr<FileSource> src;
        std::unique_ptr<ExtractorHelper> ext;
        bool opened  = fixture.create("Ringtones-\xe8\x80\xb3\xe8\x81\x86\xe7\xbd\x91.ogg", ".ogg",
                                      src, ext);
        ok          &= check(opened && ext != nullptr, "ExtractorSpec ogg source/extractor opened");
        ok &= check(ext && ext->initCheck() == sdk_utils::OK, "ExtractorSpec ogg initCheck");
        if (opened && ext && ext->initCheck() == sdk_utils::OK) {
            AudioSpec s  = ext->getAudioSpec();
            ok          &= check(s.sampleRate > 0, "ExtractorSpec ogg sampleRate");
            ok          &= check(s.numChannel > 0, "ExtractorSpec ogg numChannel");
            ok          &= check(s.durationMs > 0, "ExtractorSpec ogg durationMs");
            // OGG/Vorbis: bitsPerSample/format NOT asserted (lossy)
        }
    }

    // AAC
    {
        std::shared_ptr<FileSource> src;
        std::unique_ptr<ExtractorHelper> ext;
        bool opened  = fixture.create("48000_fltp_1.aac", ".aac", src, ext);
        ok          &= check(opened && ext != nullptr, "ExtractorSpec aac source/extractor opened");
        ok &= check(ext && ext->initCheck() == sdk_utils::OK, "ExtractorSpec aac initCheck");
        if (opened && ext && ext->initCheck() == sdk_utils::OK) {
            AudioSpec s  = ext->getAudioSpec();
            ok          &= check(s.sampleRate > 0, "ExtractorSpec aac sampleRate");
            ok          &= check(s.numChannel > 0, "ExtractorSpec aac numChannel");
            ok          &= check(s.bitsPerSample == 16, "ExtractorSpec aac bitsPerSample");
            ok          &= check(s.format != AudioFormatUnknown, "ExtractorSpec aac format");
            ok          &= check(s.durationMs > 0, "ExtractorSpec aac durationMs");
        }
    }

    // M4A
    {
        std::shared_ptr<FileSource> src;
        std::unique_ptr<ExtractorHelper> ext;
        bool opened  = fixture.create("\xe6\x91\x87\xe6\xbb\x9a\xe4\xb9\x90_Freesound.m4a", ".m4a",
                                      src, ext);
        ok          &= check(opened && ext != nullptr, "ExtractorSpec m4a source/extractor opened");
        ok &= check(ext && ext->initCheck() == sdk_utils::OK, "ExtractorSpec m4a initCheck");
        if (opened && ext && ext->initCheck() == sdk_utils::OK) {
            AudioSpec s  = ext->getAudioSpec();
            ok          &= check(s.sampleRate > 0, "ExtractorSpec m4a sampleRate");
            ok          &= check(s.numChannel > 0, "ExtractorSpec m4a numChannel");
            ok          &= check(s.durationMs > 0, "ExtractorSpec m4a durationMs");
        }
    }

    // ASF
    {
        std::shared_ptr<FileSource> src;
        std::unique_ptr<ExtractorHelper> ext;
        bool opened = fixture.create("\xe8\x90\xa8\xe5\x85\x8b\xe6\x96\xaf\xe6\x9c\xba.asf", ".asf",
                                     src, ext);
        ok &= check(opened && ext != nullptr, "ExtractorSpec asf source/extractor opened");
        ok &= check(ext && ext->initCheck() == sdk_utils::OK, "ExtractorSpec asf initCheck");
        if (opened && ext && ext->initCheck() == sdk_utils::OK) {
            AudioSpec s  = ext->getAudioSpec();
            ok          &= check(s.sampleRate > 0, "ExtractorSpec asf sampleRate");
            ok          &= check(s.numChannel > 0, "ExtractorSpec asf numChannel");
            ok          &= check(s.durationMs > 0, "ExtractorSpec asf durationMs");
        }
    }

    // APE
    {
        std::shared_ptr<FileSource> src;
        std::unique_ptr<ExtractorHelper> ext;
        bool opened  = fixture.create("music-ape.ape", ".ape", src, ext);
        ok          &= check(opened && ext != nullptr, "ExtractorSpec ape source/extractor opened");
        ok &= check(ext && ext->initCheck() == sdk_utils::OK, "ExtractorSpec ape initCheck");
        if (opened && ext && ext->initCheck() == sdk_utils::OK) {
            AudioSpec s  = ext->getAudioSpec();
            ok          &= check(s.sampleRate > 0, "ExtractorSpec ape sampleRate");
            ok          &= check(s.numChannel > 0, "ExtractorSpec ape numChannel");
            ok          &= check(s.bitsPerSample > 0, "ExtractorSpec ape bitsPerSample");
            ok          &= check(s.format != AudioFormatUnknown, "ExtractorSpec ape format");
            ok          &= check(s.durationMs > 0, "ExtractorSpec ape durationMs");
        }
    }

    // MKV
    {
        std::shared_ptr<FileSource> src;
        std::unique_ptr<ExtractorHelper> ext;
        bool opened  = fixture.create("music-mkv.mkv", ".mkv", src, ext);
        ok          &= check(opened && ext != nullptr, "ExtractorSpec mkv source/extractor opened");
        ok &= check(ext && ext->initCheck() == sdk_utils::OK, "ExtractorSpec mkv initCheck");
        if (opened && ext && ext->initCheck() == sdk_utils::OK) {
            AudioSpec s  = ext->getAudioSpec();
            ok          &= check(s.sampleRate > 0, "ExtractorSpec mkv sampleRate");
            ok          &= check(s.numChannel > 0, "ExtractorSpec mkv numChannel");
            ok          &= check(s.durationMs > 0, "ExtractorSpec mkv durationMs");
        }
    }

    // WMA (uses ASFExtractor)
    {
        std::shared_ptr<FileSource> src;
        std::unique_ptr<ExtractorHelper> ext;
        bool opened
            = fixture.create("\xe5\x8d\x81\xe4\xb8\x83\xe5\xb2\x81-\xe9\x99\xb6\xe5\x96\x86.96.wma",
                             ".wma", src, ext);
        ok &= check(opened && ext != nullptr, "ExtractorSpec wma source/extractor opened");
        ok &= check(ext && ext->initCheck() == sdk_utils::OK, "ExtractorSpec wma initCheck");
        if (opened && ext && ext->initCheck() == sdk_utils::OK) {
            AudioSpec s  = ext->getAudioSpec();
            ok          &= check(s.sampleRate > 0, "ExtractorSpec wma sampleRate");
            ok          &= check(s.numChannel > 0, "ExtractorSpec wma numChannel");
            ok          &= check(s.durationMs > 0, "ExtractorSpec wma durationMs");
        }
    }

    // AMR（#527 起走通用 avformat 读取器；素材换成真 AMR-NB）
    {
        std::shared_ptr<FileSource> src;
        std::unique_ptr<ExtractorHelper> ext;
        bool opened  = fixture.create("music-amr.amr", ".amr", src, ext);
        ok          &= check(opened && ext != nullptr, "ExtractorSpec amr source/extractor opened");
        ok &= check(ext && ext->initCheck() == sdk_utils::OK, "ExtractorSpec amr initCheck");
        if (opened && ext && ext->initCheck() == sdk_utils::OK) {
            AudioSpec s  = ext->getAudioSpec();
            ok          &= check(s.sampleRate == 8000, "ExtractorSpec amr sampleRate");
            ok          &= check(s.numChannel == 1, "ExtractorSpec amr numChannel");
            ok          &= check(s.durationMs > 0, "ExtractorSpec amr durationMs");
        }
    }

    return ok;
}

bool run_group(const std::string &group)
{
    bool ok = init_logger();

    if (group == "core") {
        ok &= test_audio_common();
        ok &= test_file_search();
        return ok;
    }

    if (group == "resample") {
        ok &= test_resample();
        return ok;
    }

    if (group == "decode") {
        ok &= test_decode();
        return ok;
    }

    if (group == "media") {
        ok &= test_media_smoke();
        return ok;
    }

    if (group == "extractor") {
        ok &= test_extractor_spec();
        return ok;
    }

    if (group == "extractor_iso") {
        ok &= test_extractor_isolated();
        return ok;
    }

    if (group == "player") {
        ok &= test_player_api();
        return ok;
    }

    // 不要给 all 再注册 ctest 目标：它就是 core/resample/decode/extractor/player 的并集，
    // 那 120 条函数体断言在上面的目标里已经各跑一遍（#367 已把该槽位换成 extractor_iso）。
    // 留作本地一次跑全的手动入口。
    if (group == "all") {
        ok &= test_audio_common();
        ok &= test_file_search();
        ok &= test_resample();
        ok &= test_decode();
        ok &= test_extractor_spec();
        ok &= test_player_api();
        return ok;
    }

    std::printf("Unknown group: %s\n", group.c_str());
    std::printf("Valid groups: core | resample | decode | media | extractor | extractor_iso | "
                "player | all\n");
    return false;
}

} // namespace

int main(int argc, char **argv)
{
    std::string group = "all";
    if (argc >= 2 && argv[1] != nullptr) {
        group = argv[1];
    }
    if (group == "media") {
        if (argc >= 3 && argv[2] != nullptr) {
#if defined(_WIN32)
            _putenv_s("SB_MEDIA_FILTER", argv[2]);
#else
            setenv("SB_MEDIA_FILTER", argv[2], 1);
#endif
        }
        if (argc >= 4 && argv[3] != nullptr) {
#if defined(_WIN32)
            _putenv_s("SB_MEDIA_LIMIT", argv[3]);
#else
            setenv("SB_MEDIA_LIMIT", argv[3], 1);
#endif
        }
    }

    bool ok = run_group(group);
    if (!ok) {
        std::printf("\nSDK test group failed: %s\n", group.c_str());
        return 1;
    }

    std::printf("\nSDK test group passed: %s\n", group.c_str());
    return 0;
}
