#define LOG_TAG "ID3"
#include "ID3.h"
#include "ByteUtils.h"
#include "LogWrapper.h"
#include <cassert>
#include <cstdlib>
#include <cstring>

using namespace sdk_utils;


ID3::Iterator::Iterator(const ID3 &parent, const char *id)
    : mParent(parent)
    , mID(NULL)
    , mOffset(mParent.mFirstFrameOffset)
    , mFrameData(NULL)
    , mFrameSize(0)
{
    if (id) {
        mID = strdup(id);
    }

    findFrame();
}

ID3::Iterator::~Iterator()
{
    if (mID) {
        free(mID);
        mID = NULL;
    }
}

bool ID3::Iterator::done() const
{
    return mFrameData == NULL;
}

void ID3::Iterator::next()
{
    if (mFrameData == NULL) {
        return;
    }

    mOffset += mFrameSize;

    findFrame();
}

void ID3::Iterator::getID(std::string *id) const
{
    id->append("");

    if (mFrameData == NULL) {
        return;
    }

    if (mParent.mVersion == ID3_V2_2) {
        id->append((const char *)&mParent.mData[mOffset], 3);
    } else if (mParent.mVersion == ID3_V2_3 || mParent.mVersion == ID3_V2_4) {
        id->append((const char *)&mParent.mData[mOffset], 4);
    } else {
        CHECK(mParent.mVersion == ID3_V1 || mParent.mVersion == ID3_V1_1);

        switch (mOffset) {
        case 3:
            id->append("TT2");
            break;
        case 33:
            id->append("TP1");
            break;
        case 63:
            id->append("TAL");
            break;
        case 93:
            id->append("TYE");
            break;
        case 97:
            id->append("COM");
            break;
        case 126:
            id->append("TRK");
            break;
        case 127:
            id->append("TCO");
            break;
        default:
            CHECK(!"should not be here.");
            break;
        }
    }
}

// the 2nd argument is used to get the data following the \0 in a comment field
void ID3::Iterator::getString(std::string *id, std::string *comment) const
{
    getstring(id, false);
    if (comment != NULL) {
        getstring(comment, true);
    }
}

// comment fields (COM/COMM) contain an initial short descriptor, followed by \0,
// followed by more data. The data following the \0 can be retrieved by setting
// "otherdata" to true.
void ID3::Iterator::getstring(std::string *id, bool otherdata) const
{
    id->append("");

    const uint8_t *frameData = mFrameData;
    if (frameData == NULL) {
        return;
    }

    uint8_t encoding = *frameData;

    if (mParent.mVersion == ID3_V1 || mParent.mVersion == ID3_V1_1) {
        if (mOffset == 126 || mOffset == 127) {
            // Special treatment for the track number and genre.
            char tmp[16];
            snprintf(tmp, sizeof(tmp), "%d", (int)*frameData);

            id->append(tmp);
            return;
        }

        // this is supposed to be ISO-8859-1, but pass it up as-is to the caller, who will figure
        // out the real encoding
        id->append((const char *)frameData, mFrameSize);
        return;
    }

    if (mFrameSize < getHeaderLength() + 1) {
        return;
    }
    size_t n = mFrameSize - getHeaderLength() - 1;
    if (otherdata) {
        if (n < 5) {
            return;
        }
        // skip past the encoding, language, and the 0 separator
        frameData += 4;
        int32_t i  = n - 4;
        while (--i >= 0 && *++frameData != 0)
            ;
        int skipped = (frameData - mFrameData);
        if (skipped >= (int)n) {
            return;
        }
        n -= skipped;
    }

    if (n <= 0) {
        return;
    }

    if (encoding == 0x00) {
        // supposedly ISO 8859-1
        id->append((const char *)frameData + 1, n);
    } else if (encoding == 0x03) {
        // supposedly UTF-8
        id->append((const char *)(frameData + 1), n);
    } else if (encoding == 0x02) {
        LOGW("ID3 2.2 tags with UCS-2 encoding are not supported");
        // not supported
        // supposedly UTF-16 BE, no byte order mark.
        // API wants number of characters, not number of bytes...
        //         int len                   = n / 2;
        //         const char16_t *framedata = (const char16_t *)(frameData + 1);
        //         char16_t *framedatacopy   = NULL;
        // #if BYTE_ORDER == LITTLE_ENDIAN
        //         if (len > 0) {
        //             framedatacopy = new (std::nothrow) char16_t[len];
        //             if (framedatacopy == NULL) {
        //                 return;
        //             }
        //             for (int i = 0; i < len; i++) {
        //                 framedatacopy[i] = bswap_16(framedata[i]);
        //             }
        //             framedata = framedatacopy;
        //         }
        // #endif
        //         id->append(framedata, len);
        //         if (framedatacopy != NULL) {
        //             delete[] framedatacopy;
        //         }
    } else if (encoding == 0x01) {
        LOGW("ID3 2.2 tags with UCS-2 encoding are not supported");
        // not supported
        // UCS-2
        // API wants number of characters, not number of bytes...
        // int len = n / 2;
        // if (len == 0) {
        //     return;
        // }
        // const char16_t *framedata = (const char16_t *)(frameData + 1);
        // char16_t *framedatacopy   = NULL;
        // if (*framedata == 0xfffe) {
        //     // endianness marker != host endianness, convert & skip
        //     if (len <= 1) {
        //         return; // nothing after the marker
        //     }
        //     framedatacopy = new (std::nothrow) char16_t[len];
        //     if (framedatacopy == NULL) {
        //         return;
        //     }
        //     for (int i = 0; i < len; i++) {
        //         framedatacopy[i] = bswap_16(framedata[i]);
        //     }
        //     framedata = framedatacopy;
        //     // and skip over the marker
        //     framedata++;
        //     len--;
        // } else if (*framedata == 0xfeff) {
        //     // endianness marker == host endianness, skip it
        //     if (len <= 1) {
        //         return; // nothing after the marker
        //     }
        //     framedata++;
        //     len--;
        // }

        // // check if the resulting data consists entirely of 8-bit values
        // bool eightBit = true;
        // for (int i = 0; i < len; i++) {
        //     if (framedata[i] > 0xff) {
        //         eightBit = false;
        //         break;
        //     }
        // }
        // if (eightBit) {
        //     // collapse to 8 bit, then let the media scanner client figure out the real encoding
        //     char *frame8 = new (std::nothrow) char[len];
        //     if (frame8 != NULL) {
        //         for (int i = 0; i < len; i++) {
        //             frame8[i] = framedata[i];
        //         }
        //         id->append(frame8, len);
        //         delete[] frame8;
        //     } else {
        //         id->append(framedata, len);
        //     }
        // } else {
        //     id->append(framedata, len);
        // }

        // if (framedatacopy != NULL) {
        //     delete[] framedatacopy;
        // }
    }
}

const uint8_t *ID3::Iterator::getData(size_t *length) const
{
    *length = 0;

    if (mFrameData == NULL) {
        return NULL;
    }

    // Prevent integer underflow
    if (mFrameSize < getHeaderLength()) {
        return NULL;
    }

    *length = mFrameSize - getHeaderLength();

    return mFrameData;
}

size_t ID3::Iterator::getHeaderLength() const
{
    if (mParent.mVersion == ID3_V2_2) {
        return 6;
    } else if (mParent.mVersion == ID3_V2_3 || mParent.mVersion == ID3_V2_4) {
        return 10;
    } else {
        CHECK(mParent.mVersion == ID3_V1 || mParent.mVersion == ID3_V1_1);
        return 0;
    }
}

void ID3::Iterator::findFrame()
{
    for (;;) {
        mFrameData = NULL;
        mFrameSize = 0;

        if (mParent.mVersion == ID3_V2_2) {
            if (mOffset + 6 > mParent.mSize) {
                return;
            }

            if (!memcmp(&mParent.mData[mOffset], "\0\0\0", 3)) {
                return;
            }

            mFrameSize = (mParent.mData[mOffset + 3] << 16) | (mParent.mData[mOffset + 4] << 8)
                | mParent.mData[mOffset + 5];

            if (mFrameSize == 0) {
                return;
            }
            mFrameSize += 6; // add tag id and size field

            // Prevent integer overflow in validation
            if (SIZE_MAX - mOffset <= mFrameSize) {
                return;
            }

            if (mOffset + mFrameSize > mParent.mSize) {
                LOG_DEBUG(LOG_TAG,
                          "partial frame at offset %zu (size = %zu, bytes-remaining = %zu)",
                          mOffset, mFrameSize, mParent.mSize - mOffset - (size_t)6);
                return;
            }

            mFrameData = &mParent.mData[mOffset + 6];

            if (!mID) {
                break;
            }

            char id[4];
            memcpy(id, &mParent.mData[mOffset], 3);
            id[3] = '\0';

            if (!strcmp(id, mID)) {
                break;
            }
        } else if (mParent.mVersion == ID3_V2_3 || mParent.mVersion == ID3_V2_4) {
            if (mOffset + 10 > mParent.mSize) {
                return;
            }

            if (!memcmp(&mParent.mData[mOffset], "\0\0\0\0", 4)) {
                return;
            }

            size_t baseSize = 0;
            if (mParent.mVersion == ID3_V2_4) {
                if (!ParseSyncsafeInteger(&mParent.mData[mOffset + 4], &baseSize)) {
                    return;
                }
            } else {
                baseSize = U32_AT(&mParent.mData[mOffset + 4]);
            }

            if (baseSize == 0) {
                return;
            }

            // Prevent integer overflow when adding
            if (SIZE_MAX - 10 <= baseSize) {
                return;
            }

            mFrameSize = 10 + baseSize; // add tag id, size field and flags

            // Prevent integer overflow in validation
            if (SIZE_MAX - mOffset <= mFrameSize) {
                return;
            }

            if (mOffset + mFrameSize > mParent.mSize) {
                LOG_DEBUG(LOG_TAG,
                          "partial frame at offset %zu (size = %zu, bytes-remaining = %zu)",
                          mOffset, mFrameSize, mParent.mSize - mOffset - (size_t)10);
                return;
            }

            uint16_t flags = U16_AT(&mParent.mData[mOffset + 8]);

            if ((mParent.mVersion == ID3_V2_4 && (flags & 0x000c))
                || (mParent.mVersion == ID3_V2_3 && (flags & 0x00c0))) {
                // Compression or encryption are not supported at this time.
                // Per-frame unsynchronization and data-length indicator
                // have already been taken care of.

                LOG_DEBUG(LOG_TAG,
                          "Skipping unsupported frame (compression, encryption "
                          "or per-frame unsynchronization flagged");

                mOffset += mFrameSize;
                continue;
            }

            mFrameData = &mParent.mData[mOffset + 10];

            if (!mID) {
                break;
            }

            char id[5];
            memcpy(id, &mParent.mData[mOffset], 4);
            id[4] = '\0';

            if (!strcmp(id, mID)) {
                break;
            }
        } else {
            CHECK(mParent.mVersion == ID3_V1 || mParent.mVersion == ID3_V1_1);

            if (mOffset >= mParent.mSize) {
                return;
            }

            mFrameData = &mParent.mData[mOffset];

            switch (mOffset) {
            case 3:
            case 33:
            case 63:
                mFrameSize = 30;
                break;
            case 93:
                mFrameSize = 4;
                break;
            case 97:
                if (mParent.mVersion == ID3_V1) {
                    mFrameSize = 30;
                } else {
                    mFrameSize = 29;
                }
                break;
            case 126:
                mFrameSize = 1;
                break;
            case 127:
                mFrameSize = 1;
                break;
            default:
                CHECK(!"Should not be here, invalid offset.");
                break;
            }

            if (!mID) {
                break;
            }

            std::string id;
            getID(&id);

            if (id == mID) {
                break;
            }
        }

        mOffset += mFrameSize;
    }
}
