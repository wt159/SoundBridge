#include "FileSearch.h"
#include "LogWrapper.h"
#include "Utf8Path.h"
#include <boost/filesystem.hpp>
#include <iostream>

#define LOG_TAG "FileSearch"

namespace fs = boost::filesystem;

std::vector<std::string>
recursiveFileSearch(const std::string &rootDir,
                    std::unordered_map<std::string, standardExtractors> extractorMap)
{
    std::vector<std::string> fileVec;
    fs::path rootPath(rootDir);

    if (!fs::exists(rootPath) || !fs::is_directory(rootPath)) {
        LOG_FATAL(LOG_TAG, "Invalid directory: %s", rootDir.c_str());
        return fileVec;
    }

    fs::recursive_directory_iterator iter(rootPath);
    fs::recursive_directory_iterator end;

    while (iter != end) {
        // 扩展名是格式线索而非路径比较：归一化（补前导点 + 小写）后再查白名单，
        // 与 ExtractorFactory::isSupportedExtension 同口径（#382：`.WAV` 曾被静默漏掉）。
        const std::string extensionName
            = normalizeExtractorExtension(iter->path().extension().string());
        if (fs::is_regular_file(*iter) && extractorMap.find(extensionName) != extractorMap.end()) {
            fileVec.push_back(sdk_utils::toUtf8String(iter->path()));
            LOG_DEBUG(LOG_TAG, "file name:%s",
                      sdk_utils::toUtf8String(iter->path().filename()).c_str());
        }

        boost::system::error_code ec;
        iter.increment(ec);

        if (ec) {
            LOG_ERROR(LOG_TAG, "Error accessing file: %s", ec.message().c_str());
        }
    }
    return fileVec;
}
