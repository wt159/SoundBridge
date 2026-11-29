# 零断言取证：`AudioDevice` 可注入面与失败构造能力（票 #341）

> 只读取证。未改源码、未跑构建/测试、未动 git。检索一律限定路径（`sdk/audio/device/`、`sdk/test/`、`docs/`、`doc/`、`sdk/3rdparty/SDL-release-2.28.1/src/`）。
> 被测文件：`sdk/test/unit/test_audio_device_lifecycle.cpp`（12 例 / 5 个 `CHECK`，L13、L78、L86、L106、L116）。

## 1. 结论

1. 12 例里有 **7 例不新增任何接缝就能变红**（#1 #2 #3 #5 #7 #10 #12），只需把「只调用」换成对已存在返回值的等值断言。
2. 另有 **3 例只能做弱判**（#4 #6 #11）：`close()` / `stop()` 恒返回 0（`AudioDevice.cpp:313-333`），可观测的只剩 `isOpen()`，分辨力低。
3. 余下 **2 例是假绿而非零断言**（#8 #9）：`-1` 来自「设备未 open」，不是 null / 零长度守卫——生产代码没有 null 检查（`AudioDevice.cpp:170-180`），而零长度在 open 设备上真实返回 0（`SDL_audio.c:597-601`）。这两例的断言方向与真实契约相反，属契约问题不是接缝问题。
4. 需要 3 类失败构造能力（open / start / write 失败），**三类都已被 ADR 0011 的设备装饰器覆盖**；对 `AudioDevice` 本体只有「未 open」一类是真实可构造的失败。
5. **不必新增接缝。** 最小方案是复用仓内已有的 `AudioDeviceDouble`（0 个新函数），它可绕开 `MusicPlayer` 直接包住真实 `AudioDevice`。
6. `write` 的「部分写」不可构造，且**契约上不可表达**：返回值是 `int`（0 / −1），不携带字节数；`SDL_QueueAudio` 全有或全无。

## 2. 12 例逐条取证

「只调用不判」的关键行（原文）：

```
L46  device.start();       // Should not crash or handle gracefully
L55  device.stop();
L66  device.start();
L67  device.stop();
L94  int written = device.write(data, sizeof(data));   // written may be 0 if not started
```

| # | 用例名 | 当前断言数 | 能否判 | 需要的失败构造 | 现有接缝 / 需新增 |
|---|---|---|---|---|---|
| 1 | `default construction initializes` | 1（L13，但 `getAudioSpec` 恒 `return 0`——`AudioDevice.cpp:100-104`，属恒真） | 可判（现在） | 无 | 无：改成 `sampleRate==44100` / `numChannel==2` / `S16`，先例 `test_audio_device.cpp:163-165` |
| 2 | `open succeeds` | 0 | 可判（现在） | 无 | 无：`open()==0` 后 `CHECK(isOpen())`；失败支 `CHECK(ret==-1)` |
| 3 | `open twice returns error or handles gracefully` | 0 | 可判（现在，确定性最强） | 无 | 无：第二次 `CHECK(==-1)`，守卫见 `AudioDevice.cpp:108-111` |
| 4 | `close without open is safe` | 0 | 弱判 | 无 | 无：`close()` 恒 0，只能 `CHECK(!isOpen())`（未开也是 false，分辨力≈0） |
| 5 | `start without open is safe` | 0 | 可判（现在） | 无 | 无：`CHECK(start()==-1)`，真分支 `AudioDevice.cpp:148-151` |
| 6 | `stop without start is safe` | 0 | 弱判 | 无 | 无：`stop()` 恒 0（`AudioDevice.cpp:329-333`），只能判 `isOpen()` 仍为 true |
| 7 | `full lifecycle: open -> start -> stop -> close` | 0 | 可判（现在） | 无 | 无：`start()==0`、`isOpen()`、重复 `start()==0`（幂等，`AudioDevice.cpp:152-154`） |
| 8 | `write with null data returns error` | 1（L78，假绿） | 不可（断言方向错） | 无（要判需改生产） | **需改生产代码**：`Impl::write` 无 null 守卫；open 后传 NULL 会走到 `SDL_memcpy(..., NULL, n)`（`SDL_dataqueue.c:220`） |
| 9 | `write with zero length returns error` | 1（L86，假绿） | 条件可判 | 无 | 无：改写为「未 open 时 write 返回 −1」即诚实；若坚持判零长度，须先决定契约（open 设备上真实是 0） |
| 10 | `write after open fills buffer` | 0 | 可判（现在） | 无 | 无：`written==0` + `queued>=1024` + clear 后 `0`，先例 `test_audio_device.cpp:216-223` |
| 11 | `getQueuedBytes returns 0 initially` | 1（L106，假绿） | 弱判 | 无 | 无：0 来自「未 open」（`AudioDevice.cpp:184-186`）；须补 open + write 4096 后读数 |
| 12 | `clearQueue resets queue` | 1（L116，空转） | 可判（现在） | 无 | 无：先 write 4096 再 clear，否则断言恒真 |

合计：**可判 7 / 弱判 3 / 假绿 2**。

## 3. `AudioDevice` 接口与实现要点

| 事实 | 位置 |
|---|---|
| `AudioDevice : public IAudioDevice, public NonCopyable`，11 个 `override`，pimpl | `sdk/audio/device/AudioDevice.h:22-47` |
| `IAudioDevice` 纯虚接口 11 法；注释写明「生产唯一实现是 AudioDevice；测试用装饰器替身包住它」 | `sdk/audio/device/IAudioDevice.h:17-36` |
| `open()`：`m_isOpen` 守卫先返回 −1；`SDL_OpenAudioDevice` 返回 0 即失败 | `AudioDevice.cpp:106-124` |
| `close()`：内部 `void`，未 open 只打日志就返回；公开包装恒 `return 0` | `AudioDevice.cpp:126-137`、`:313-317` |
| `start()`：**未 open 返回 −1**；已 start 返回 0（幂等）；`SDL_PauseAudioDevice` 无返回值，故「open 成功但 start 失败」在 SDL 层不存在 | `AudioDevice.cpp:144-158` |
| `stop()`：内部 `void`；公开包装恒 `return 0` | `AudioDevice.cpp:160-168`、`:329-333` |
| `write()`：只判 `m_isOpen`/`m_deviceID`，**无 data / len 校验**，直接透传 `SDL_QueueAudio` 的 `int` | `AudioDevice.cpp:170-180` |
| `getQueuedBytes()`：未 open 返回 0 | `AudioDevice.cpp:182-188` |
| `clearQueue()`：未 open 时 no-op | `AudioDevice.cpp:190-195` |
| `SDL_QueueAudio`：`len==0` 直接 `rc=0`；失败只有 OOM 回滚；无部分写语义 | `SDL_audio.c:584-604`（`597` 为 len 门）、`SDL_dataqueue.c:175-231` |
| dummy 下同进程只允许一个输出设备，第二次 open 返回 0 并报 `Audio device already open` | `SDL_dummyaudio.c:53`、`SDL_audio.c:1334-1348`（实测见 `device-double-evidence.md` §3 末） |

**现有替身**：`sdk/test/mocks/` 下 4 个文件——`AudioMocks.hpp` 只有 decode/data 回调 mock（`:6`、`:24`），`HttpMocks.hpp`、`PlayerMocks.hpp`，设备侧唯一替身是 `AudioDeviceDouble.hpp`（装饰器：一次性计数脚本 `failOpenAtCall` / `failStartAtCall` / `failWriteAtCall` / `failZeroWriteAtCall` + `setOpenFailureEnabled`，`close()` 清零，`getQueuedBytes`/`isOpen` 直通内层，`:28-32`、`:59-63`、`:92`）。

**`test_audio_device.cpp` 的 24 例怎么测**：全部 `AudioDevice device;` 直接用**真实设备**，零替身、零注入，靠 `if (openResult == 0)` 门控——dummy 下 open 成功才断言，成功支的断言是真的（`:216-223`），失败支 `CHECK(openResult == -1)`（`:229`）。它可判的前提是 CI 设了 `SDL_AUDIODRIVER=dummy`（`sdk-windows.yml:48`、`sdk-coverage.yml:69`）。

**先例**：`FileSource::setReadDelayForTest` / `setProbeDelayForTest`（声明 `FileSource.h:42-56`，实现 `FileSource.cpp:240-253`）的形态是「函数只做 `atomic::store(release)`，默认 0；消费点 `load(acquire)` 后 `if (delay > 0)`」。默认路径零开销由**默认值 0 + 分支前置**保证，不靠调用方自觉。

## 4. 最小注入面提案

**提案：0 个新函数，复用 `AudioDeviceDouble`。** 该头文件已在同一可执行目标里被相对包含（`test_player_integration.cpp:4` 的 `#include "../mocks/AudioDeviceDouble.hpp"`；`test_audio_device_lifecycle.cpp` 同属 `UnitTests`，见 `sdk/test/CMakeLists.txt:149`、`:177-195`），无需改 CMake。

用法（设备层状态机取证，不经 `MusicPlayer`）：

```cpp
auto inner  = std::make_shared<AudioDevice>();
AudioDeviceDouble dev(inner);
dev.failOpenAtCall(1);
CHECK(dev.open() == -1);        // 失败由替身造
CHECK(!dev.isOpen());           // 以下三条读的是真实 AudioDevice 的状态
CHECK(dev.start() == -1);
CHECK(dev.write(buf, 4096) == -1);
```

语义与参数即既有签名：`failOpenAtCall(size_t ordinal)`（第 N 次 open 返回 −1，一次性）、`failStartAtCall(size_t)`、`failWriteAtCall(size_t)`、`failZeroWriteAtCall(size_t)`（仅全零负载）、`setOpenFailureEnabled(bool)`（开关式，用于「每次都必须失败」）。`close()` 清脚本。

**「默认路径行为不变」的证明点（三条，都可指到行）**：
1. 替身只存在于测试代码（`sdk/test/mocks/`），生产构造链仍 `m_audioDev = std::make_shared<AudioDevice>()`（`MusicPlayer.cpp:210`），没有任何生产文件包含替身头。
2. `AudioDevice` 内不存在任何 `ForTest` 静态或成员（`grep static` 只命中 4 个 `constexpr` 默认值，`AudioDevice.cpp:21-24`）；#110 的 `setForceOpenFailureForTest` 已退役，ADR 0011 第 29 条要求不留两端都缺的中间态，现状已满足。
3. 测试替身的失败注入只发生在 `IAudioDevice` 虚派发边界，不进解码线程、不进消费拍（与 `FileSource` 的读延迟钩子不同类）。

**与 ADR 0011 的一致性**：一致处——复用其「抽接口 + 测试侧装饰器 + 一次性计数脚本 + `close()` 清零」四项决策，且不复活静态钩子（ADR 0011 备选 (b) 已被否决）。**需登记的一处偏差**：ADR 0011 只写了替身的安装方式「遗留类 `MusicPlayer` 的 `setAudioDeviceForTest()`，`play()` 前调用」（`:23`），未写「替身可作为被测设备对象的直接包装」。本提案属第二种用法，不违反接口边界（替身仍是测试代码里的装饰器），但应在 ADR 0011 补一句，否则后来者会以为替身必须经 `MusicPlayer`。

**不建议的方案**：在 `AudioDevice::Impl` 上加 SDL 层失败钩子（函数指针 / 静态开关）——与 ADR 0011 第 29 条正面冲突，且 `start` 的真实失败在 SDL 层根本不存在（`SDL_PauseAudioDevice` 无返回值），造出来的只会是假失败。

## 5. 与 `deviceWriteFailures` 先例的手法对照

先例链条：`doc/buffering-switching-spec.md:378-380` 的 2026-11-21 注记宣布「dummy 下不可构造、永久口径」作废 → ADR 0011 决策「抽 `IAudioDevice` + 装饰器脚本」→ 落地为 `AudioDeviceDouble` → 用例 `test_player_integration.cpp:1476-1520`（C1 正常分支）、`:1525-1578`（C2 静音分支）、`:1581-1610`（C3 start 失败）；记账侧 `AudioStreamDecoder.cpp:356-359`、调用点 `MusicPlayer.cpp:879`、`:923`。

手法拆成四步，本票逐条对照：

| 手法 | 先例做法 | 本文件能否照搬 |
|---|---|---|
| ① 把「不可构造」换成「在替身里构造」 | 不指望 SDL 报错，让装饰器在第 N 次调用返回 −1 | **能**，但只有 open/start/write 三个点，且对 `AudioDevice` 本体只有 open 失败是真注入 |
| ② 断言「恰好一次」而非「非零」 | `deviceWriteFailures == 1`（`test_player_integration.cpp:1515`）——开关式失败每拍累积、无上界，分辨力为零（ADR 0011 `:25`） | **不能**：本文件每例只调用 1 次，没有「次数」维度；只能做等值断言 |
| ③ 分支归属由脚本条件保证，不靠旁证 | 只让「全零负载」的 write 失败，素材用非零方波（`:1528`、`:1561`） | 不适用（本文件无分支竞争） |
| ④ 断言绑定「设备处于 open 状态」 | ADR 0010 `:36`「读数为 0 的歧义」；C1 用「注入后队列继续增长」证明写恢复（`:1509`） | **必须照搬**：#11 的 `getQueuedBytes()==0` 正是这个歧义，改法就是补 open + write |

一句话差异：先例解决的是「失败根本不会发生」，本文件的问题主要是「失败会发生但没人看返回值和状态」——所以先例的接缝对本文件**只在 #8/#9 之外有用**，而 #8/#9 的病灶是契约写错，接缝治不了。

## 6. 顺带发现的既有文档漂移（建议随票登记，不改原文）

- `IAudioDevice.h:29-30` 写「重复 start 视为失败（−1）」，实现是幂等返回 0（`AudioDevice.cpp:152-154`，注释 `:146-147` 明确「既有幂等判据依赖这一点」）。按接口注释写 #7 的断言会直接红。
- `ADR 0010:67`「`AudioDevice::start()` 恒返回 0」已过期：现未 open 返回 −1——这正是 #5 可判的原因。
- `ADR 0011:11` 引 `sdk/MusicPlayer.cpp:156` 造设备，现值在 `:210`。
