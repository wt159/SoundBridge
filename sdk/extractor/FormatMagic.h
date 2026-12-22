#pragma once

#include "DataSource.hpp"
#include <cstddef>
#include <cstdint>
#include <string>

// 扩展名 ↔ 魔数的唯一真源：工厂的魔数回退与各提取器的 sniff() 都查这里。
// 新增或修改魔数只改 FormatMagic.cpp 的规则表，不要在提取器里再手写字节/偏移/掩码。
namespace format_magic {

// ID3v2 前缀长度：0 = 无前缀；声明合法时返回 10 + tagSize；声明超出整份文件时
// 只认 10 字节头（与 mp3 的 clamp 规则一致，规格 10.#19）。size 是整份文件可用
// 字节数，data 只需前 10 字节有效。AAC 的 init 与 sniff 共用这一份逻辑。
size_t id3PrefixSize(const uint8_t *data, size_t size);

// 按规则表序探测 source 头部，返回首个命中的规范扩展名（".wav" / ".aiff" /
// ".flac" / ".ogg" / ".mp3" / ".ape" / ".mkv" / ".aac" / ".asf" / ".m4a" /
// ".amr"）；无命中返回空串。
std::string sniffExtensionByMagic(DataSourceBase *source);

// 规范扩展名的魔数是否命中（提取器的静态 sniff() 委托到这里）。
bool matchesMagic(DataSourceBase *source, const char *extension);

} // namespace format_magic
