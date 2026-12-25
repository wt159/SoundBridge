#pragma once

// 跨平台 TCP send 的 SIGPIPE 抑制（与 libavformat/tcp.c 的 MSG_NOSIGNAL 策略一致）：
// Linux / Unix 下向已关闭对端连续写数据时，第 1 次 send 可能仍写入内核缓冲或返回
// ECONNRESET（不发信号），对端内核随后回 RST，下一次 send 返回 -1/EPIPE 并向进程投递
// SIGPIPE（默认处置直接杀死整个进程）。MSG_NOSIGNAL 只抑制本次 send 的 SIGPIPE，让错误
// 走原有的 -1/EPIPE 返回值分支；不修改进程全局信号处置，避免 signal(SIGPIPE, SIG_IGN)
// 那样改变宿主程序或其它模块的信号语义。Windows 无 SIGPIPE，flags 恒为 0。
#ifdef _WIN32
#include <winsock2.h>
#else
#include <sys/socket.h>
#endif

namespace socket_send {

inline int noSigPipeFlags()
{
#ifdef MSG_NOSIGNAL
    return MSG_NOSIGNAL;
#else
    return 0;
#endif
}

// 单次 send：长度与返回值沿用调用点原有的 int 语义（成功返回写入字节数，失败 -1）。
template <typename SocketT> int sendNoSigPipe(SocketT s, const char *data, int len)
{
    return ::send(s, data, len, noSigPipeFlags());
}

} // namespace socket_send
