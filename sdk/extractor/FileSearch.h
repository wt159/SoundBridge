#pragma once
#include "ExtractorHelper.hpp"
#include <string>
#include <vector>

// 白名单按扩展名匹配，大小写不敏感；口径与 ExtractorFactory::isSupportedExtension
// 相同，都走 normalizeExtractorExtension（#382）。
std::vector<std::string>
recursiveFileSearch(const std::string &rootDir,
                    std::unordered_map<std::string, standardExtractors> extractorMap
                    = defaultExtractorMap);
