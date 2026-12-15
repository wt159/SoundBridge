#include "ErrorCode.hpp"
#include "soundbridge/error.h"

#include <cstddef>
#include <cstdint>

namespace soundbridge {

const ErrorInfo &GetErrorInfo(ErrorCode code)
{
    static_assert(sizeof(ErrorInfo) == sizeof(sdk::ErrorCodeInfo), "ABI mismatch");
    static_assert(offsetof(ErrorInfo, module) == offsetof(sdk::ErrorCodeInfo, module),
                  "ErrorInfo module offset mismatch");
    static_assert(offsetof(ErrorInfo, severity) == offsetof(sdk::ErrorCodeInfo, severity),
                  "ErrorInfo severity offset mismatch");
    static_assert(offsetof(ErrorInfo, recoverable) == offsetof(sdk::ErrorCodeInfo, recoverable),
                  "ErrorInfo recoverable offset mismatch");
    static_assert(offsetof(ErrorInfo, action) == offsetof(sdk::ErrorCodeInfo, action),
                  "ErrorInfo action offset mismatch");
    static_assert(offsetof(ErrorInfo, message) == offsetof(sdk::ErrorCodeInfo, message),
                  "ErrorInfo message offset mismatch");
    static_assert(sizeof(ErrorInfo::recoverable) == sizeof(sdk::ErrorCodeInfo::recoverable),
                  "ErrorInfo recoverable size mismatch");

    // #556：两份 ErrorCode 的手抄数值必须逐值相等（只钉 size 与首值挡不住中间漂移）。
    static_assert(static_cast<int32_t>(ErrorCode::Ok)
                      == static_cast<int32_t>(sdk::ErrorCode::Ok),
                  "ErrorCode::Ok mismatch");
    static_assert(static_cast<int32_t>(ErrorCode::FileOpenFailed)
                      == static_cast<int32_t>(sdk::ErrorCode::FileOpenFailed),
                  "ErrorCode::FileOpenFailed mismatch");
    static_assert(static_cast<int32_t>(ErrorCode::ExtractorUnsupported)
                      == static_cast<int32_t>(sdk::ErrorCode::ExtractorUnsupported),
                  "ErrorCode::ExtractorUnsupported mismatch");
    static_assert(static_cast<int32_t>(ErrorCode::ExtractorInitFailed)
                      == static_cast<int32_t>(sdk::ErrorCode::ExtractorInitFailed),
                  "ErrorCode::ExtractorInitFailed mismatch");
    static_assert(static_cast<int32_t>(ErrorCode::DecodeInitFailed)
                      == static_cast<int32_t>(sdk::ErrorCode::DecodeInitFailed),
                  "ErrorCode::DecodeInitFailed mismatch");
    static_assert(static_cast<int32_t>(ErrorCode::DataTruncated)
                      == static_cast<int32_t>(sdk::ErrorCode::DataTruncated),
                  "ErrorCode::DataTruncated mismatch");
    static_assert(static_cast<int32_t>(ErrorCode::DataCorrupted)
                      == static_cast<int32_t>(sdk::ErrorCode::DataCorrupted),
                  "ErrorCode::DataCorrupted mismatch");
    static_assert(static_cast<int32_t>(ErrorCode::ResampleInitFailed)
                      == static_cast<int32_t>(sdk::ErrorCode::ResampleInitFailed),
                  "ErrorCode::ResampleInitFailed mismatch");
    static_assert(static_cast<int32_t>(ErrorCode::ResampleFailed)
                      == static_cast<int32_t>(sdk::ErrorCode::ResampleFailed),
                  "ErrorCode::ResampleFailed mismatch");
    static_assert(static_cast<int32_t>(ErrorCode::PlaylistEmpty)
                      == static_cast<int32_t>(sdk::ErrorCode::PlaylistEmpty),
                  "ErrorCode::PlaylistEmpty mismatch");
    static_assert(static_cast<int32_t>(ErrorCode::PlayerNoCurrent)
                      == static_cast<int32_t>(sdk::ErrorCode::PlayerNoCurrent),
                  "ErrorCode::PlayerNoCurrent mismatch");
    static_assert(static_cast<int32_t>(ErrorCode::AudioDeviceOpenFailed)
                      == static_cast<int32_t>(sdk::ErrorCode::AudioDeviceOpenFailed),
                  "ErrorCode::AudioDeviceOpenFailed mismatch");
    static_assert(static_cast<int32_t>(ErrorCode::AudioDeviceStartFailed)
                      == static_cast<int32_t>(sdk::ErrorCode::AudioDeviceStartFailed),
                  "ErrorCode::AudioDeviceStartFailed mismatch");
    static_assert(static_cast<int32_t>(ErrorCode::Unknown)
                      == static_cast<int32_t>(sdk::ErrorCode::Unknown),
                  "ErrorCode::Unknown mismatch");

    // 兄弟枚举同样逐成员对齐（弹窗的 Module / Severity / Action 行经 static_cast 桥接）。
    static_assert(static_cast<int>(ErrorModule::Unknown)
                      == static_cast<int>(sdk::ErrorModule::Unknown),
                  "ErrorModule::Unknown mismatch");
    static_assert(static_cast<int>(ErrorModule::File) == static_cast<int>(sdk::ErrorModule::File),
                  "ErrorModule::File mismatch");
    static_assert(static_cast<int>(ErrorModule::Extractor)
                      == static_cast<int>(sdk::ErrorModule::Extractor),
                  "ErrorModule::Extractor mismatch");
    static_assert(static_cast<int>(ErrorModule::Decode)
                      == static_cast<int>(sdk::ErrorModule::Decode),
                  "ErrorModule::Decode mismatch");
    static_assert(static_cast<int>(ErrorModule::Resample)
                      == static_cast<int>(sdk::ErrorModule::Resample),
                  "ErrorModule::Resample mismatch");
    static_assert(static_cast<int>(ErrorModule::Playlist)
                      == static_cast<int>(sdk::ErrorModule::Playlist),
                  "ErrorModule::Playlist mismatch");
    static_assert(static_cast<int>(ErrorModule::AudioDevice)
                      == static_cast<int>(sdk::ErrorModule::AudioDevice),
                  "ErrorModule::AudioDevice mismatch");
    static_assert(static_cast<int>(ErrorModule::Player)
                      == static_cast<int>(sdk::ErrorModule::Player),
                  "ErrorModule::Player mismatch");

    static_assert(static_cast<int>(ErrorSeverity::Info)
                      == static_cast<int>(sdk::ErrorSeverity::Info),
                  "ErrorSeverity::Info mismatch");
    static_assert(static_cast<int>(ErrorSeverity::Warning)
                      == static_cast<int>(sdk::ErrorSeverity::Warning),
                  "ErrorSeverity::Warning mismatch");
    static_assert(static_cast<int>(ErrorSeverity::Error)
                      == static_cast<int>(sdk::ErrorSeverity::Error),
                  "ErrorSeverity::Error mismatch");
    static_assert(static_cast<int>(ErrorSeverity::Fatal)
                      == static_cast<int>(sdk::ErrorSeverity::Fatal),
                  "ErrorSeverity::Fatal mismatch");

    static_assert(static_cast<int>(ErrorAction::None) == static_cast<int>(sdk::ErrorAction::None),
                  "ErrorAction::None mismatch");
    static_assert(static_cast<int>(ErrorAction::SkipTrack)
                      == static_cast<int>(sdk::ErrorAction::SkipTrack),
                  "ErrorAction::SkipTrack mismatch");
    static_assert(static_cast<int>(ErrorAction::StopPlayback)
                      == static_cast<int>(sdk::ErrorAction::StopPlayback),
                  "ErrorAction::StopPlayback mismatch");
    static_assert(static_cast<int>(ErrorAction::CheckFile)
                      == static_cast<int>(sdk::ErrorAction::CheckFile),
                  "ErrorAction::CheckFile mismatch");
    static_assert(static_cast<int>(ErrorAction::ReportBug)
                      == static_cast<int>(sdk::ErrorAction::ReportBug),
                  "ErrorAction::ReportBug mismatch");

    const sdk::ErrorCodeInfo &info = sdk::GetErrorInfo(static_cast<sdk::ErrorCode>(code));
    return reinterpret_cast<const ErrorInfo &>(info);
}

const char *ToString(ErrorModule module)
{
    return sdk::ToString(static_cast<sdk::ErrorModule>(module));
}

const char *ToString(ErrorSeverity severity)
{
    return sdk::ToString(static_cast<sdk::ErrorSeverity>(severity));
}

const char *ToString(ErrorAction action)
{
    return sdk::ToString(static_cast<sdk::ErrorAction>(action));
}

std::string FormatError(ErrorCode code, const std::string &detail)
{
    return sdk::FormatError(static_cast<sdk::ErrorCode>(code), detail);
}

} // namespace soundbridge
