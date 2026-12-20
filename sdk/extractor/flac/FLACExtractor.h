#pragma once

#include "AudioBuffer.h"
#include "AudioDecode.h"
#include "DataSource.hpp"
#include "ExtractorHelper.hpp"
#include "FLACFrameReader.h"
#include "NonCopyable.hpp"
#include <memory>
#include <vector>

// Overview of the FLAC bitstream.

// fLaC marker: added at the start of the stream, followed by one or more metadata blocks.

// Metadata blocks: FLAC supports 128 block types; currently defined below.

//     STREAMINFO: Contains the information about the whole stream.
//     APPLICATION: This is used by third-party applications for identification.
//     PADDING: It is used to reserve space for metadata if the metadata will be edited after
//     encoding. When the metadata is edited, the padding is replaced by the actual metadata.
//     SEEKTABLE: An optional table to store seek points.
//     VORBIS_COMMENT: Used to store human-readable key/value pairs.
//     CUESHEET: Used to store cue sheet information.
//     PICTURE: Used to store pictures.
// FRAME: audio data is composed of one or more audio frames.

//     FRAME_HEADER: Contains the basic information about the stream.
//     SUBFRAME: To decrease the complexity, individual subframes are coded separately within a
//     frame (one frame per channel). FRAME_FOOTER: Contains the CRC of the complete frame.

struct FileMark {
    uint8_t id[4]; /* fLaC */
};

enum MetaDataBlockType {
    STREAMINFO     = 0,
    PADDING        = 1,
    APPLICATION    = 2,
    SEEKTABLE      = 3,
    VORBIS_COMMENT = 4,
    CUESHEET       = 5,
    PICTURE        = 6,
    UNKNOWN        = 127
};

struct MetaDataBlockHeader {
    uint8_t isLastBlock : 1;
    uint8_t type        : 7;
    uint32_t blockSize  : 24;
};

struct MetaDataBlock_StreamInfo {
    uint16_t minBlockSize;
    uint16_t maxBlockSize;
    uint32_t minFrameSize;
    uint32_t maxFrameSize;
    uint32_t sampleRate;
    uint8_t channels;
    uint8_t bitsPerSample;
    uint64_t totalSamples;
    uint8_t md5[16];
};

struct MetaDataBlock_Padding {
    uint8_t dummy;
};

struct MetaDataBlock_Application {
    uint8_t id[4];
    uint8_t *data;
};

struct MetaData_SeekPoint {
    uint64_t sampleNumber;
    uint64_t streamOffset;
    uint32_t frameSamples;
};

struct MetaDataBlock_SeekTable {
    uint32_t numPoints;
    MetaData_SeekPoint *points;
};

struct MetaData_VorbisCommentEntry {
    uint32_t length;
    uint8_t *entry;
};

struct MetaDataBlock_VorbisComment {
    MetaData_VorbisCommentEntry vendorString;
    uint32_t numComments;
    MetaData_VorbisCommentEntry *comments;
};

struct MetaData_CurSheetIndex {
    uint64_t offset;
    uint64_t number;
};

struct Metadata_CueSheetTrack {
    uint64_t offset;
    uint8_t number;
    char isrc[13];
    uint32_t type         : 1;
    uint32_t pre_emphasis : 1;
    uint8_t num_indices;
    MetaData_CurSheetIndex *indices;
};

struct MetaDataBlock_CueSheet {
    char mediaCatalogNumber[128];
    uint64_t leadInSamples;
    bool isCd;
    uint8_t numTracks;
    Metadata_CueSheetTrack *tracks;
};

enum MetaData_PictureType {
    METADATA_PICTURE_TYPE_OTHER                = 0, /**< Other */
    METADATA_PICTURE_TYPE_FILE_ICON_STANDARD   = 1, /**< 32x32 pixels 'file icon' (PNG only) */
    METADATA_PICTURE_TYPE_FILE_ICON            = 2, /**< Other file icon */
    METADATA_PICTURE_TYPE_FRONT_COVER          = 3, /**< Cover (front) */
    METADATA_PICTURE_TYPE_BACK_COVER           = 4, /**< Cover (back) */
    METADATA_PICTURE_TYPE_LEAFLET_PAGE         = 5, /**< Leaflet page */
    METADATA_PICTURE_TYPE_MEDIA                = 6, /**< Media (e.g. label side of CD) */
    METADATA_PICTURE_TYPE_LEAD_ARTIST          = 7, /**< Lead artist/lead performer/soloist */
    METADATA_PICTURE_TYPE_ARTIST               = 8, /**< Artist/performer */
    METADATA_PICTURE_TYPE_CONDUCTOR            = 9, /**< Conductor */
    METADATA_PICTURE_TYPE_BAND                 = 10, /**< Band/Orchestra */
    METADATA_PICTURE_TYPE_COMPOSER             = 11, /**< Composer */
    METADATA_PICTURE_TYPE_LYRICIST             = 12, /**< Lyricist/text writer */
    METADATA_PICTURE_TYPE_RECORDING_LOCATION   = 13, /**< Recording Location */
    METADATA_PICTURE_TYPE_DURING_RECORDING     = 14, /**< During recording */
    METADATA_PICTURE_TYPE_DURING_PERFORMANCE   = 15, /**< During performance */
    METADATA_PICTURE_TYPE_VIDEO_SCREEN_CAPTURE = 16, /**< Movie/video screen capture */
    METADATA_PICTURE_TYPE_FISH                 = 17, /**< A bright coloured fish */
    METADATA_PICTURE_TYPE_ILLUSTRATION         = 18, /**< Illustration */
    METADATA_PICTURE_TYPE_BAND_LOGOTYPE        = 19, /**< Band/artist logotype */
    METADATA_PICTURE_TYPE_PUBLISHER_LOGOTYPE   = 20, /**< Publisher/Studio logotype */
    METADATA_PICTURE_TYPE_UNDEFINED
};

struct MetaDataBlock_Picture {
    MetaData_PictureType type;
    char *mimeType;
    uint8_t *description;
    uint32_t width;
    uint32_t height;
    uint32_t depth;
    uint32_t numColors;
    uint32_t dataLength;
    uint8_t *data;
};

struct MetaDataBlock_Unknown {
    uint8_t data[0];
};

struct MetaDataBlock {
    MetaDataBlockHeader header;
    union {
        MetaDataBlock_StreamInfo streamInfo;
        MetaDataBlock_Padding padding;
        MetaDataBlock_Application application;
        MetaDataBlock_SeekTable seekTable;
        MetaDataBlock_VorbisComment vorbisComment;
        MetaDataBlock_CueSheet cueSheet;
        MetaDataBlock_Picture picture;
        MetaDataBlock_Unknown unknown;
    } data;
};

enum AudioFrameHeaderBlockingStrategy {
    FIXED_BLOCKING_STRATEGY    = 0,
    VARIABLE_BLOCKING_STRATEGY = 1
};

struct AudioFrameHeader {
    uint16_t syncCode        : 14;
    uint8_t blockingReserved : 1;
    uint8_t blockingStrategy : 1;
    uint8_t bsCode           : 4;
    uint8_t srCode           : 4;
    uint8_t chMode           : 4;
    uint8_t bpsCode          : 3;
    uint8_t reserved         : 1;
    uint8_t sampleRateCode   : 4;
    uint8_t frameNumber[2];
    uint8_t sampleNumber[3];
    uint8_t blockSize[2];
    uint8_t *data;
    uint8_t crc8;
};

struct AudioSubFrame {
    uint8_t type;
    uint8_t wastedBits;
    uint8_t *data;
};

struct AudioFrameFooter {
    uint16_t crc16;
};

struct AudioFrame {
    AudioFrameHeader header;
    std::vector<AudioSubFrame> subFrameVec;
    AudioFrameFooter footer;
};

struct FLACHeader {
    FileMark fileMark;
    std::vector<MetaDataBlock> metaDataBlockVec;
    std::vector<AudioFrame> audioFrameVec;
};

class FLACExtractor : public ExtractorHelper, public NonCopyable {
public:
    explicit FLACExtractor(DataSourceBase *source);
    static bool sniff(DataSourceBase *source);
    virtual sdk_utils::status_t initCheck() { return m_initCheck; }
    virtual AudioSpec getAudioSpec() { return m_spec; }
    virtual AudioCodecID getAudioCodecID() { return m_audioCodecID; }
    virtual AudioBuffer::AudioBufferPtr getMetaData() { return nullptr; }
    virtual DataSourceBase *getDataSource() { return m_dataSource; }
    virtual off64_t getDataSize() { return m_dataSize; }
    virtual off64_t getAudioDataOffset() { return m_audioDataOffset; }
    virtual std::string getLyrics() const override { return m_lyrics; }

    // —— 包工厂的单包面（#60 / ADR 0003）——
    // FLAC 没有 ffmpeg demux：init 期只留 O(1) 定长摘要（spec / 时长 / 数据起点 / 数据长度），
    // 帧边界由 FLACFrameReader 在播放期按 offset 现场重算。首包是流头（fLaC + 元数据块），
    // 之后每包一帧；总数事先未知，用 kUnknownPacketCount 表示「读到为止」。
    virtual size_t packetCount() { return ExtractorHelper::kUnknownPacketCount; }
    virtual AudioBuffer::AudioBufferPtr packetAt(size_t index);
    virtual bool seekPacketByte(int64_t offset);
    virtual int64_t packetBytePosition() const;

    // 分配记账：只报播放期解复用缓冲的实际容量（O(1)）。init 期不持有 payload，
    // 交出去的包归解码侧记账（alloc/free 增量），这里不再重复计一份。
    virtual size_t heldPayloadBytes() const
    {
        return m_reader != nullptr ? m_reader->heldBytes() : 0;
    }
    virtual ~FLACExtractor();

private:
    sdk_utils::status_t init();
    // demux 面在**播放期**创建（规格 4.3 所有权清单：demux 句柄由解码侧创建、随任务释放）。
    FLACFrameReader *reader();

private:
    DataSourceBase *m_dataSource;
    AudioCodecID m_audioCodecID;
    sdk_utils::status_t m_initCheck;
    bool m_validFormat;
    AudioSpec m_spec;
    off64_t m_audioDataOffset;
    off64_t m_dataSize;
    // STREAMINFO 声明的最大帧字节数（0 表示未知）：只用来定扫描缓冲上限，不建索引。
    size_t m_maxFrameBytes;
    std::unique_ptr<FLACFrameReader> m_reader;
    size_t m_nextPacketIndex;
    // 当前包序列的起点：新任务为 0，native seek 之后为目标偏移
    int64_t m_sequenceOffset;
    // 探测期解析并归一化后的内嵌歌词原文（无则空串，见 ExtractorHelper::getLyrics）。
    std::string m_lyrics;
};
