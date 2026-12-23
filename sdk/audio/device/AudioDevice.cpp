#include "AudioDevice.h"
#include "LogWrapper.h"
#include <SDL.h>
#include <iostream>
#include <map>

#define LOG_TAG "AudioDevice"
class AudioDevice::Impl {
private:
    using AudioDevSpec = std::pair<std::string, SDL_AudioSpec>;
    SDL_AudioDeviceID m_deviceID;
    SDL_version m_version;
    int m_deviceNum;
    int m_driverNum;
    SDL_AudioSpec m_sdlSpec;
    bool m_isOpen;
    bool m_isStart;
    std::map<uint64_t, AudioDevSpec> m_devSpecList;
    std::map<uint16_t, std::string> m_driverList;
    static constexpr int m_defaultFreq     = 44100;
    static constexpr int m_defaultChannels = 2;
    static constexpr int m_defaultSamples  = 882;
    static constexpr int m_defaultFormat   = AUDIO_S16SYS;

public:
    Impl();
    ~Impl();
    int getDeviceList(std::vector<AudDevPair> &devList);
    int selectDevice(uint64_t id);
    int getAudioSpec(AudioSpec &spec);
    int open();
    void close();
    bool isOpen() const;
    int start();
    void stop();
    int write(const void *data, size_t len);
    size_t getQueuedBytes() const;
    void clearQueue();

private:
    void printInfo();
    void printfSDLAudioSpec(SDL_AudioSpec *spec);
    void SDLAudioSpec2AudioSpec(const SDL_AudioSpec &sdlSpec, AudioSpec &spec);
};

AudioDevice::Impl::Impl()
    : m_deviceID(0)
    , m_deviceNum(0)
    , m_driverNum(0)
    , m_sdlSpec()
    , m_isOpen(false)
    , m_isStart(false)
{
    SDL_VERSION(&m_version);
    m_devSpecList.clear();
    m_driverList.clear();
    // SDL2 要求先 SDL_Init 再枚举设备；失败时保留空的枚举结果并记录错误
    // （无音频后端的 headless 环境属可预期降级，不改变构造接口语义）。
    if (SDL_Init(SDL_INIT_AUDIO) != 0) {
        LOG_ERROR(LOG_TAG, "SDL_Init(SDL_INIT_AUDIO) failed: %s", SDL_GetError());
    } else {
        m_deviceNum = SDL_GetNumAudioDevices(0);
        if (m_deviceNum < 0) {
            LOG_ERROR(LOG_TAG, "SDL_GetNumAudioDevices failed: %s", SDL_GetError());
            m_deviceNum = 0;
        }
        for (int i = 0; i < m_deviceNum; i++) {
            const char *devName = SDL_GetAudioDeviceName(i, 0);
            if (devName == nullptr) {
                LOG_WARNING(LOG_TAG, "SDL_GetAudioDeviceName(%d) returned null", i);
                continue;
            }
            SDL_AudioSpec spec;
            if (SDL_GetAudioDeviceSpec(i, 0, &spec) != 0) {
                LOG_WARNING(LOG_TAG, "SDL_GetAudioDeviceSpec(%d) failed: %s", i, SDL_GetError());
                continue;
            }
            m_devSpecList.emplace(std::make_pair(i, std::make_pair(std::string(devName), spec)));
        }
        m_driverNum = SDL_GetNumAudioDrivers();
        if (m_driverNum < 0) {
            LOG_ERROR(LOG_TAG, "SDL_GetNumAudioDrivers failed: %s", SDL_GetError());
            m_driverNum = 0;
        }
        for (int i = 0; i < m_driverNum; i++) {
            const char *driver = SDL_GetAudioDriver(i);
            if (driver == nullptr) {
                continue;
            }
            m_driverList.emplace(std::make_pair(i, std::string(driver)));
        }
    }

    printInfo();

    m_sdlSpec.freq     = m_defaultFreq;
    m_sdlSpec.format   = m_defaultFormat;
    m_sdlSpec.channels = m_defaultChannels;
    m_sdlSpec.samples  = m_defaultSamples;
    m_sdlSpec.callback = NULL;
    m_sdlSpec.userdata = nullptr;
}

AudioDevice::Impl::~Impl()
{
    SDL_Quit();
}

int AudioDevice::Impl::getDeviceList(std::vector<AudDevPair> &devList)
{
    (void)devList;
    // 设备枚举显式不支持（#584 裁决）：恒返回空表，不造桩。
    // 产品不做多输出设备选择（doc/app-ui-spec.md §809）；将来实现另立票。
    return 0;
}

int AudioDevice::Impl::selectDevice(uint64_t id)
{
    (void)id;
    // 设备选择显式不支持（#584 裁决）：任何 id 恒返回 -1。
    return -1;
}

int AudioDevice::Impl::getAudioSpec(AudioSpec &spec)
{
    // 单一真源：由 m_sdlSpec 派生。open 前是请求规格，open 成功后是 SDL 回填的 obtained；
    // open() 的守卫保证两者的 PCM 字段一致（见下），所以调用方不依赖“缓存副本”也能拿到有效规格。
    SDLAudioSpec2AudioSpec(m_sdlSpec, spec);
    return 0;
}

int AudioDevice::Impl::open()
{
    if (m_isOpen) {
        LOG_ERROR(LOG_TAG, "Audio device is already open");
        return -1;
    }
    LOG_DEBUG(LOG_TAG, "sdl spec format: %d", m_sdlSpec.format);
    SDL_AudioSpec obtained;
    m_deviceID = SDL_OpenAudioDevice(nullptr, 0, &m_sdlSpec, &obtained, 0);

    if (m_deviceID == 0) {
        LOG_ERROR(LOG_TAG, "SDL_OpenAudioDevice failed: %s", SDL_GetError());
        return -1;
    }
    // allowed_changes = 0：SDL 承诺 obtained 保留请求的 PCM 规格（freq / format / channels），
    // 硬件不匹配时由 SDL 内部转换（SDL_audio.h SDL_OpenAudioDevice 文档）。而解码/重采样目标
    // 在 open 之前就按请求规格固定，若 obtained 真的偏离，继续播放只会把字节按错误格式解释；
    // 这里直接拒绝 open，不把错配带进播放链路（原 m_devSpec 与 obtained 不一致的债）。
    if (obtained.freq != m_sdlSpec.freq || obtained.format != m_sdlSpec.format
        || obtained.channels != m_sdlSpec.channels) {
        LOG_ERROR(LOG_TAG,
                  "SDL_OpenAudioDevice returned mismatched spec: obtained %d Hz fmt %d ch %d, "
                  "requested %d Hz fmt %d ch %d",
                  obtained.freq, obtained.format, (int)obtained.channels, m_sdlSpec.freq,
                  m_sdlSpec.format, (int)m_sdlSpec.channels);
        SDL_CloseAudioDevice(m_deviceID);
        m_deviceID = 0;
        return -1;
    }
    m_sdlSpec = obtained;
    printfSDLAudioSpec(&m_sdlSpec);
    m_isOpen = true;
    return 0;
}

void AudioDevice::Impl::close()
{
    if (!m_isOpen) {
        return; // 未打开时幂等早退：清理路径无条件 close，不构成错误
    }
    if (m_deviceID != 0) {
        SDL_CloseAudioDevice(m_deviceID);
        m_deviceID = 0;
    }
    m_isOpen = false;
}

bool AudioDevice::Impl::isOpen() const
{
    return m_isOpen;
}

int AudioDevice::Impl::start()
{
    // 未 open 才是失败：`_play()` 在「播放中重复 play()」时也会走到这里，设备已在跑
    // 属于幂等成功，不能上报 AudioDeviceStartFailed（既有幂等判据依赖这一点）。
    if (!m_isOpen) {
        LOG_ERROR(LOG_TAG, "Audio device is not open");
        return -1;
    }
    if (m_isStart) {
        return 0;
    }
    SDL_PauseAudioDevice(m_deviceID, 0);
    m_isStart = true;
    return 0;
}

void AudioDevice::Impl::stop()
{
    if (!m_isStart || !m_isOpen) {
        return; // 未启动/未打开时幂等早退，避免清理路径误报 ERROR
    }
    SDL_PauseAudioDevice(m_deviceID, 1);
    m_isStart = false;
}

int AudioDevice::Impl::write(const void *data, size_t len)
{
    if (!m_isOpen || m_deviceID == 0) {
        return -1;
    }
    int ret = SDL_QueueAudio(m_deviceID, data, len);
    if (ret != 0) {
        LOG_ERROR(LOG_TAG, "SDL_QueueAudio failed: %s", SDL_GetError());
    }
    return ret;
}

size_t AudioDevice::Impl::getQueuedBytes() const
{
    if (!m_isOpen || m_deviceID == 0) {
        return 0;
    }
    return SDL_GetQueuedAudioSize(m_deviceID);
}

void AudioDevice::Impl::clearQueue()
{
    if (m_isOpen && m_deviceID != 0) {
        SDL_ClearQueuedAudio(m_deviceID);
    }
}

void AudioDevice::Impl::printInfo()
{
    LOG_INFO(LOG_TAG, "SDL version: %d.%d.%d", (int)m_version.major, (int)m_version.minor,
             (int)m_version.patch);
    LOG_INFO(LOG_TAG, "Audio device number: %d", m_deviceNum);
    for (auto &dev : m_devSpecList) {
        LOG_INFO(LOG_TAG, "----------------------------------------");
        LOG_INFO(LOG_TAG, "Device ID: %d", dev.first);
        LOG_INFO(LOG_TAG, "Device name: %s", dev.second.first.data());
        LOG_INFO(LOG_TAG, "Device spec: ");
        LOG_INFO(LOG_TAG, "  freq: %d", dev.second.second.freq);
        LOG_INFO(LOG_TAG, "  format: %d", dev.second.second.format);
        LOG_INFO(LOG_TAG, "  channels: %d", (int)dev.second.second.channels);
        LOG_INFO(LOG_TAG, "  silence: %d", (int)dev.second.second.silence);
        LOG_INFO(LOG_TAG, "  samples: %d", dev.second.second.samples);
        LOG_INFO(LOG_TAG, "  size: %d", dev.second.second.size);
        LOG_INFO(LOG_TAG, "  callback: %p", (void *)dev.second.second.callback);
        LOG_INFO(LOG_TAG, "  userdata: %p", (void *)dev.second.second.userdata);
        LOG_INFO(LOG_TAG, "----------------------------------------");
    }
    LOG_INFO(LOG_TAG, "----------------------------------------");
    LOG_INFO(LOG_TAG, "Audio Driver number: %d", m_driverNum);
    for (auto &driver : m_driverList) {
        LOG_INFO(LOG_TAG, "----------------------------------------");
        LOG_INFO(LOG_TAG, "Driver ID: %d", driver.first);
        LOG_INFO(LOG_TAG, "Driver name: %s", driver.second.data());
        LOG_INFO(LOG_TAG, "----------------------------------------");
    }
}

void AudioDevice::Impl::printfSDLAudioSpec(SDL_AudioSpec *spec)
{
    LOG_DEBUG(LOG_TAG, "----------------------------------------");
    LOG_DEBUG(LOG_TAG, "  freq: %d", spec->freq);
    LOG_DEBUG(LOG_TAG, "  format: %d", spec->format);
    LOG_DEBUG(LOG_TAG, "  channels: %d", (int)spec->channels);
    LOG_DEBUG(LOG_TAG, "  silence: %d", (int)spec->silence);
    LOG_DEBUG(LOG_TAG, "  samples: %d", spec->samples);
    LOG_DEBUG(LOG_TAG, "  size: %d", spec->size);
    LOG_DEBUG(LOG_TAG, "  callback: %p", (void *)spec->callback);
    LOG_DEBUG(LOG_TAG, "  userdata: %p", (void *)spec->userdata);
    LOG_DEBUG(LOG_TAG, "----------------------------------------");
}

void AudioDevice::Impl::SDLAudioSpec2AudioSpec(const SDL_AudioSpec &sdlSpec, AudioSpec &spec)
{
    spec.sampleRate = sdlSpec.freq;
    spec.numChannel = sdlSpec.channels;
    switch (sdlSpec.format) {
    case AUDIO_U8:
        spec.format = AudioFormatU8;
        break;
    case AUDIO_S8:
        spec.format = AudioFormatS8;
        break;
    case AUDIO_U16:
        spec.format = AudioFormatU16;
        break;
    case AUDIO_U16MSB:
        spec.format = AudioFormatU16BE;
        break;
    case AUDIO_S16:
        spec.format = AudioFormatS16;
        break;
    case AUDIO_S16MSB:
        spec.format = AudioFormatS16BE;
        break;
    case AUDIO_S32:
        spec.format = AudioFormatS32;
        break;
    case AUDIO_S32MSB:
        spec.format = AudioFormatS32BE;
        break;
    case AUDIO_F32:
        spec.format = AudioFormatFLT32;
        break;
    case AUDIO_F32MSB:
        spec.format = AudioFormatFLT32BE;
        break;
    default:
        LOG_FATAL(LOG_TAG, "Audio format not supported");
        break;
    }
    spec.bytesPerSample = getBytePreSampleByAudioFormat(spec.format);
    spec.bitsPerSample  = spec.bytesPerSample * 8;
}

AudioDevice::AudioDevice()
    : m_impl(new Impl())
{
}

AudioDevice::~AudioDevice() { }

std::vector<AudioDevice::AudDevPair> AudioDevice::getDeviceList()
{
    std::vector<AudDevPair> devList;
    m_impl->getDeviceList(devList);
    return devList;
}

int AudioDevice::getDeviceSpec(AudioSpec &spec)
{
    return m_impl->getAudioSpec(spec);
}

int AudioDevice::selectDevice(uint64_t id)
{
    return m_impl->selectDevice(id);
}

int AudioDevice::open()
{
    return m_impl->open();
}

int AudioDevice::close()
{
    m_impl->close();
    return 0;
}

bool AudioDevice::isOpen() const
{
    return m_impl->isOpen();
}

int AudioDevice::start()
{
    return m_impl->start();
}

int AudioDevice::stop()
{
    m_impl->stop();
    return 0;
}

int AudioDevice::write(const void *data, size_t len)
{
    return m_impl->write(data, len);
}

size_t AudioDevice::getQueuedBytes() const
{
    return m_impl->getQueuedBytes();
}

void AudioDevice::clearQueue()
{
    m_impl->clearQueue();
}
