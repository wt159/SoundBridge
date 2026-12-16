# 事实核对：门禁硬化事实底盘（分支保护与必需检查 · 审计扩项落点 · 警告面存量）

> 时点快照：**2026-12-17**，`master` = `5e5b881a104acbd97b8dc7ed32f21760d43d9923`
> （2026-12-17 00:30 +0800，合并 PR #576「覆盖率遗留裁决纯新增注记」）。
> 取证方式（全部只读）：
> - `gh api` 读取仓库、分支保护、rulesets、`rules/branches/master`、check-runs 与 workflow run。
> - `gh run view <id> --log` / `--json jobs`：run `49816608988`（`sdk-coverage`，master push）、
>   run `49816609022`（`sdk-windows`，master push）、run `49846785578`（`invariants`，master push）、
>   run `49846607172`（`invariants`，纯文档 PR）。
> - 本机 Windows（MinGW g++ 7.3.0）`python scripts/audit_invariants.py --ctest`、`ctest --show-only=json-v1`；
>   在 `.workbuddy/tmp/.../cfgprobe` 做一次**全新临时 configure**（不改工作树）验证 configure 后、build 前的
>   `CTestTestfile.cmake` 与 ctest JSON。
> - 用 `build/compile_commands.json` 的 97 条编译命令（MinGW 7.3.0）追加 `-Wextra -fsyntax-only -Wno-error`
>   逐个重跑（基线/加 `-Wextra` 各 97 个 TU，临时输出只落 `.workbuddy/tmp`）。
> - WSL Ubuntu-24.04 g++ 13.3.0 以 `-fsyntax-only -Wextra -Wno-error` 手工 include 复测首方 SDK 源文件
>   （83 个 SDK TU；9 个 app TU 因本机 WSL 无 Qt5 头未测，见 §3.5 的方法说明与局限）。
> - GitHub 官方文档（URL 见各节）。
> **未改任何 tracked 文件、未提交到 master、未改任何 GitHub 仓库设置；本快照仅置于
> `research/gate-hardening-facts` 分支。** 事实与推断分开标注；行号会漂移，以「文件:行 + 原句」为准。

## 0. 结论速览

1. **仓库与保护现状**：`wt159/SoundBridge` 为 **public**、owner `wt159` 是 **User（个人账号，非组织）**、
   默认分支 `master`；`GET /branches/master/protection` 返回 **404 "Branch not protected"**，
   `/branches/master` 的 `protected=false`、`protection.enabled=false`；`GET /rulesets` 返回 `[]`；
   `GET /rules/branches/master` 返回 `[]`。即**当前 master 无任何保护、无 ruleset、无必需检查**，
   三条 CI 的红灯目前只是「红而不拦」。仓库设置：`allow_auto_merge=false`、`delete_branch_on_merge=false`、
   `allow_merge_commit/allow_squash_merge/allow_rebase_merge` 均为 `true`。
2. **可作 required check 的真实名字**：GitHub 的 workflow check 名格式是 `<job name>`（官方文档；
   不是 workflow 名）。三条 workflow 的 job 都没有另设 `name:`，所以 check 名 = job id：
   **`coverage`**（`sdk-coverage.yml`）、**`windows`**（`sdk-windows.yml`）、**`invariants`**（`invariants.yml`）。
   API 实测：commit `6f23f38b4` 的 check-runs 为 `coverage`/`windows`/`invariants` 三个，全部
   `app github-actions`、`conclusion success`；commit `5e5b881a1`（纯文档合并）只有 `invariants` 一个。
   GitHub 明确提醒：**job 名必须在所有 workflow 间唯一**，重名会造成 status check 歧义。
3. **关键坑（已证）**：`sdk-coverage` 与 `sdk-windows` 的 `push`/`pull_request` 都带 `paths` 过滤且**不含
   `doc/**`/`docs/**`**。纯文档 PR（实测 PR run `49846607172`，head `2e093e0744bebd1f10e02fd2cb98fe15337cb19a`；
   合并 commit `5e5b881a1`）**只产生 `invariants` 一个 check**，没有 `coverage`/`windows`。
   若把 `coverage` 或 `windows` 列为 required status check，**纯文档 PR 会永久停在 Pending/Expected
   （页面显示 "Waiting for status to be reported"）无法合并**——官方文档原话见 §1.3。
4. **连 `invariants` 也不是天然「每次 PR 都跑」**：按当前 paths 过滤，`invariants` 的 paths 不匹配
   **50 个 tracked 文件**（`music/**` 27、`licenses/**` 10、其余 3 条 workflow 文件 3、`installer/windows/**` 2、
   根目录 8 个：`.clang-format/.gitattributes/.gitignore/GLOSSARY.md/LICENSE/README.md/THIRD-PARTY-NOTICES.txt/codegraph.json`）；
   **34 个 tracked 文件不被三条 workflow 中任何一条匹配**（根元数据 7——上述 8 个去掉
   `THIRD-PARTY-NOTICES.txt`，它在 `sdk-coverage`/`sdk-windows` 的 paths 内——+ `music/**` 27）。
   所以**只把现状 `invariants` 设为 required 也会在「只改 README / music / licenses 等」的 PR 上卡 Expected**。
   要把 `invariants` 变成可靠的 required check，必须让它在 `pull_request` 上无条件触发（去掉 `pull_request.paths`，
   或改成总是跑、按改动决定步骤；它本身只跑 `python3 scripts/audit_invariants.py`，实测整 run 约 21–22 s）。
5. **官方规避方案的可用性判断（针对本仓库：个人账号 public 仓库）**：
   - **只 required `invariants`（不改 workflow）**：**不可用**（50 个文件不触发，见上）。
   - **`invariants` 去掉 `pull_request.paths` 后设为 required**：**最便宜、可用**；每 PR 固定一次轻量 run
     （实测约 22 s，含 checkout；审计本体 ~0.5 s），不改构建成本。
   - **`coverage` / `windows` 设为 required**：**只有把 path 过滤从 workflow 级移到 job 级（或加 change-detection
     作业 + `if:` / `if: always()` 聚合门）后才可用**。官方语义：**整个 workflow 被路径过滤跳过 → checks 永远
     Pending 阻塞；job 被 `if:` 跳过 → 报 "Success"，不阻塞 PR**（§1.3）。代价是每次 PR 仍会创建一个 workflow run /
     调度轻量 jobs（不计 16m+5.5m 构建），且必须重写两条主 workflow 的触发结构。
   - **ruleset「Require workflows to pass before merging」（`workflows` rule）**：**本仓库不可用**。官方文档说明
     ruleset workflows 在 **organization / enterprise 级**配置；本仓库 owner 是个人 User 账号。即便可用，它
     只支持 `pull_request`/`pull_request_target`/`merge_group` 并**忽略 `branches`/`paths` 等过滤**（总是触发），
     且会拦截直接 push，只适合「所有改动都走 PR」的分支。
   - **把 `doc/**` 加进两条主 workflow 的 paths**：**不解决** required 问题（仍会漏掉其他路径），且文档 PR 会触发
     16m + 5.5m 构建，代价不可接受；不推荐。
   - **required status checks 列表留空**：**可用但等于没有 CI 门禁**（仍可只保留 PR review / linear history /
     禁 force push / 禁删分支等保护）。
   - **用 `workflow_dispatch` 手动补跑让 required check 变绿**：**不可用**；官方文档明确 `workflow_dispatch` 触发的
     jobs 产生的 check 不出现在 PR checks 里、也不满足 required status check（§1.3）。
   - **另建同名 job 的 always-run workflow 补报**：官方要求 job 名跨 workflow 唯一，重名会产生歧义，**不推荐**。
6. **branch protection vs repository ruleset**：Free 公开仓库两者都可用；ruleset 支持多条、bypass actors、
   `evaluate/disabled/active`，branch protection 每条分支模式仅一条规则。两者都提供 required status checks、
   PR review 要求（含 dismiss stale / code owners / last push approval）、conversation resolution（ruleset 为
   `required_review_thread_resolution`）、linear history。**merge queue 本仓库不可用**（官方：public 仓库须为
   **organization 所有**，或 private + Enterprise Cloud）。REST 只读端点与字段见 §1.5。
7. **审计脚本扩项底盘**：`scripts/audit_invariants.py` 共 **12 个常驻审计函数**（`main()` `:585-596`）+ 可选
   `audit_ctest()`；输出辅助函数实际叫 `ok()`（`:45`）/ `bad()`（`:49`），不是 `fail()`；只读、纯标准库、
   失败返回 1 / 全过 0。`audit_coverage_gate()`（`:260`）先例是「两处真源互比，不硬编码 33」。
   `--ctest` 在两条主 workflow 都位于 **Configure 之后、Build 之前**；本次全新 configure 临时目录实测：
   **无需任何编译产物，`build/sdk/test/CTestTestfile.cmake`、`build/app/CTestTestfile.cmake` 已生成可读，
   `ctest --show-only=json-v1` 直接返回 15 个目标及 TIMEOUT/ENVIRONMENT/command 属性**（CMake/ctest 3.31.6）。
8. **可机械守卫的当前真值（实测 JSON）**：15 个 ctest 目标全部有**显式 TIMEOUT**：7 个 legacy 目标全 **60**
   （`sdk_core/resample/decode/player/extractor_iso/media_smoke/extractor_spec_tests`）；4 个 badinput 目标 **60**；
   `sdk_unit_tests` / `sdk_streaming_tests` / `sdk_interaction_tests` **180**；`sdk_app_ui_tests` **120**
   （ENVIRONMENT 含 `QT_QPA_PLATFORM=offscreen`、`SDL_AUDIODRIVER=dummy`）。命令含 `SB_MEDIA_DIR=` 的共 **9 个**：
   2 个 legacy（`sdk_media_smoke`、`sdk_extractor_spec_tests`）+ 7 个 UnitTests 目标（`sdk_unit_tests` + 4 段 badinput +
   `sdk_streaming_tests` + `sdk_interaction_tests`）；`sdk_app_ui_tests` 无。`// env-dep:` 在 tracked 代码
   `sdk/ app/ .github/ scripts/` **0 命中**（只在 `doc/test-integrity-spec.md:133/149/157` 有规则/注记）；
   ENV-4 活跃 1 处 `sdk/test/unit/test_bad_input.cpp:995`；ENV-7 设备守卫 **29 处**（全部在
   `sdk/test/unit/test_player_integration.cpp`：`no usable audio device` 27 + `device queue never accumulated` 2，
   逐行见 §2.4）。**#568 的 TestSdkSuite/doctest 计数（702/32/3292、9/8/144/143）不作门禁、不设审计项**。
9. **警告面现状（与 #562 快照相比第一方清零已落地）**：当前 `master` 根 `CMakeLists.txt:12-14` 已对
   `GNU|Clang` 首方目标加 `add_compile_options(-Werror)`（#565 D4/D5 已落地，97/97 条首方编译命令均带 `-Werror`）；
   两套正式 toolchain 仍只有 `-Wall`（`toolchain.linux_x86_64_gcc.cmake:17-18`、
   `toolchain.windows_x86_64_mingw.cmake:30-31`），**没有 `-Wextra`**；`cmake/utils.cmake:41-44` 对 GCC≥8 在
   Linux 追加 `-Wno-format`（MinGW 7.3 不追加）。CI 现行基线：**Linux run `49816608988` 项目构建 0 条 warning**
   （`-Werror` 清零后），第三方 `Build 3rdparty deps` 仍有 **228 条编译器 warning 行** + 1 条 FFmpeg configure
   `warning: skipping optional ... MPI`（`grep 'warning:'` 共 229 行）；**Windows run `49816609022` 0 条编译器
   warning**（其余 19 条 warning 字样为 Node Deprecation / CMake Warning）。本机 MinGW 7.3.0 97 TU 基线 0 条。
10. **`-Wextra` 存量（实测）**：MinGW 7.3.0 全部 97 TU 加 `-Wextra` 后新增 **11 条**告警，集中在 7 个文件：
    **10 条 `-Wunused-parameter` 全部在 6 个生产源文件**（`MusicPlayer.cpp:478` 1、`AudioDevice.cpp:88/94` 2、
    `AudioResample.cpp:100` 1、`AudioDecode.cpp:90` 1、`ASFExtractor.cpp:676/676/901/901` 4、`ID3.cpp:890` 1）；
    另 1 条 `-Wtype-limits` 在测试文件 `sdk/test/TestSdkSuite.cpp:947`。
    WSL g++ 13.3.0 对全部 **83 个 SDK 首方 TU** 复测得到**同一组 11 条**（同一 7 文件，0 条额外类别）；
    9 个 app 源 TU 在 Linux 本地未测（MinGW 下 app 为 0 条 `-Wextra`）。
11. **`-Wextra` 各档代价**：改根 `CMakeLists.txt` 不碰 toolchain、不影响 Windows 3rdparty 缓存 key、不把第三方
    228 行带入；但**增加 `-Wextra` 与 #565 D4「不新增警告类别」相悖**，需新裁决/纯新增注记。三档见 §3.6：
    维持现状（0 改动，0 存量未清）；仅首方 `-Wextra` 非致命（需 `-Wno-error=unused-parameter` 等豁免或弱化
    `-Werror`，不推荐）；首方 `-Wextra` + `-Werror`（先清 11 条、7 文件；需重跑双端 CI 确认无 GCC13/Qt 新告警）；
    分阶段（先清 11 条再单独 PR 开 `-Wextra`）为折中。**绝不要**把 `-Wextra`/`-Werror` 加进 toolchain：
    Linux 会把 228 条第三方告警带入构建/直接红；Windows toolchain 在 `sdk-windows.yml:96,223` 与
    `release-windows.yml:133,189` 的缓存 key `hashFiles(...)` 里，改动 → 缓存失效 → 重走冷构建（注释约 24 分钟）。
12. **改动面与联动**：审计扩项只动 `scripts/audit_invariants.py` + 纯新增文档注记（§7.4/§8.3、`AGENTS.md`），
    不新增 ctest 目标、不动 BadInput 55/400、判据 115 / 锚点 39 / 命令口 22 / ABI 2 / AppUiPorts 4 / ctest 15
    全部守恒；警告面若开 `-Wextra` 改根 `CMakeLists.txt` + 7 个源文件（碰 `TestSdkSuite.cpp:947` 需守住 #568
    计数不变、#567 D-2 触碰即补）；分支保护部分主要是仓库设置，若要求可靠 required checks 才需要改
    `invariants.yml` / 两条主 workflow 的 `pull_request` 触发结构。详见 §4。

---

## 1. 分支保护 / required checks 底盘

### 1.1 仓库现状（API 一手输出，2026-12-17）

| 项 | 命令 | 实测 |
|---|---|---|
| 仓库可见性/归属 | `gh api repos/wt159/SoundBridge` | `private:false`、`visibility:"public"`、`default_branch:"master"`、`allow_auto_merge:false`、`delete_branch_on_merge:false`、`allow_{merge,squash,rebase}_merge:true`；viewer `permissions.admin:true` |
| owner 类型 | `gh api users/wt159` | `{"login":"wt159","type":"User","site_admin":false}`（**个人账号，不是 organization**） |
| 分支保护（branch protection） | `gh api repos/wt159/SoundBridge/branches/master/protection` | HTTP **404**：`{"message":"Branch not protected", ...}` |
| 分支保护摘要 | `gh api repos/wt159/SoundBridge/branches/master` | `protected:false`、`protection:{enabled:false, required_status_checks:{checks:[],contexts:[],enforcement_level:"off"}}` |
| 仓库 rulesets | `gh api repos/wt159/SoundBridge/rulesets` | `[]` |
| 作用于 master 的生效规则 | `gh api repos/wt159/SoundBridge/rules/branches/master` | `[]` |
| 现有 check 结果名 | `gh api repos/wt159/SoundBridge/commits/6f23f38b4/check-runs` | `coverage`、`windows`、`invariants`（均 `github-actions`、`success`） |
| 纯文档合并 commit | `gh api repos/wt159/SoundBridge/commits/5e5b881a1/check-runs` | `total_count:1`，仅 `invariants` |

> 结论：**无保护、无 ruleset、无必需检查**；`wt159` 个人账号仓库无 org 级 ruleset / required workflows 能力。
> （只读检查，未修改任何仓库设置。）

### 1.2 三条 workflow 的 name / job / check 名 / 触发条件

事实来自 `.github/workflows/*.yml` 当前 master 行号 + run/check-run API。

| workflow 文件 | `name:` | job id（check 名） | 触发（当前） | `paths`（push master 与 pull_request 同一套） | 失败语义/时长 |
|---|---|---|---|---|---|
| `invariants.yml` | `invariants`（`:1`） | `invariants`（`:43`，无 `name:`） | `push`（`branches:[master]` + paths，`:10-23`）、`pull_request`（paths，`:24-35`，无 `branches` 过滤）、`workflow_dispatch`（`:36`） | `doc/**`、`docs/**`、`AGENTS.md`、`CMakeLists.txt`、`cmake/**`、`app/**`、`scripts/**`、`sdk/**`、`VERSION`、`.github/workflows/invariants.yml`（`:13-23` 与 `:26-35` 相同） | `ubuntu-24.04`、`timeout-minutes:10`（`:44-45`）；唯一步 `python3 scripts/audit_invariants.py`（`:51-52`），**不带 `--ctest`**；硬门禁无 `continue-on-error`；doc-only run `49846607172`：16:29:23→16:29:44Z（**约 21 s**），push run `49846785578`：22 s |
| `sdk-coverage.yml` | `sdk-coverage`（`:1`） | `coverage`（`:57`，无 `name:`） | `push`（master+paths，`:7-30`）、`pull_request`（paths，`:31-49`）、`workflow_dispatch`（`:50`） | `CMakeLists.txt`、`cmake/**`、`app/**`、`scripts/**`、`sdk/**`、`.github/workflows/sdk-coverage.yml`、`.github/workflows/release-windows.yml`、`VERSION`、`THIRD-PARTY-NOTICES.txt`、`licenses/**`、`installer/**` | `timeout-minutes:150`（`:60`）；`Configure coverage build` `:88-89` → **`Audit invariants (static, gate)` `:94-95`（`python3 scripts/audit_invariants.py --ctest`）** → `Build coverage target` `:97-98`；审计步实测 0.68 s（run `49816608988` 日志 14:21:21.97→14:21:22.66Z）；项目构建 0 warning |
| `sdk-windows.yml` | `sdk-windows`（`:1`） | `windows`（`:67`，无 `name:`） | `push`（master+paths，`:17-40`）、`pull_request`（paths，`:41-59`）、`workflow_dispatch`（`:60`） | 与 `sdk-coverage` 基本同构，但自身 workflow 换为 `.github/workflows/sdk-windows.yml`，并含 `release-windows.yml`、`CMakeLists.txt`、`cmake/**`、`app/**`、`scripts/**`、`sdk/**`、`VERSION`、`THIRD-PARTY-NOTICES.txt`、`licenses/**`、`installer/**` | `timeout-minutes:150`（`:70`）；`setup_windows_env.ps1` 在 Setup 步配置根工程（`scripts/setup_windows_env.ps1:211-218`）→ `PKG-A13` `:151-153` → **`Audit invariants (static, gate)` `:158-164`（`python scripts/audit_invariants.py --ctest`，`shell: pwsh`，`PYTHONUTF8: '1'`）** → `Build` `:166-170`；项目编译 0 warning |

**可作为 required status check 的名字**（官方规则：workflow 的 check 名格式为 `<job name>`；见
https://docs.github.com/en/repositories/configuring-branches-and-merges-in-your-repository/managing-rulesets/troubleshooting-rules
的 "Troubleshooting required status checks"：**"Workflow: The name format is `<job name>`"**、**"Required status
checks do not take workflow, matrix, or event trigger types into account."**）：

- `coverage`（不是 `sdk-coverage / coverage`；workflow 名只用于界面展示与 `concurrency` 等）
- `windows`
- `invariants`

> 注意：分支保护/ruleset 配置 required checks 时填的是上面的 **job 名**；官方还要求 **job 名跨 workflow 唯一**
> （https://docs.github.com/en/repositories/configuring-branches-and-merges-in-your-repository/managing-protected-branches/about-protected-branches
> 「make sure that job names are unique across all workflows. Using the same job name in multiple workflows can cause
> ambiguous status check results and block pull requests from being merged.」）。

### 1.3 关键坑：path 过滤跳过 → required check 永久 Pending

**官方文档原句（必须按此理解）**：

- https://docs.github.com/en/actions/how-tos/write-workflows/choose-when-workflows-run/trigger-a-workflow ：
  > "If a workflow is skipped due to path filtering, branch filtering, or a commit message, then checks associated with
  > that workflow will remain in a 'Pending' state. A pull request that requires those checks to be successful will be
  > blocked from merging."
- https://docs.github.com/en/pull-requests/how-tos/merge-and-close-pull-requests/troubleshooting-required-status-checks
  「Handling skipped but required checks」表：
  | Cause | Result | How to fix or check |
  |---|---|---|
  | A workflow is skipped by path filtering, branch filtering, or a commit message | Associated checks stay in a "Pending" state and block merging | **Avoid requiring workflows that can be skipped.** |
  | A job is skipped by a conditional | **The job reports "Success"** | See Using conditions to control job execution. |
  | A job depends on a failed job | The dependent job is skipped and may not block merging | Use `always()` with `needs` for required checks that depend on other jobs. |
  同页还列出：**"Successful check statuses are success, skipped, and neutral."**；PR 上出现 **"Waiting for status to be
  reported."**；并说明只有这些事件触发的 workflow job checks 参与 required 判定：`push`、`pull_request`、
  `pull_request_review`、`pull_request_target`、`deployment`、`deployment_status`；**`workflow_dispatch` 等其它事件
  的 checks 不出现在 PR checks 中，也不满足 required**。
- https://docs.github.com/en/repositories/configuring-branches-and-merges-in-your-repository/managing-rulesets/available-rules-for-rulesets
  「Require status checks to pass before merging」：required status checks 可以是 checks 或 statuses；未报告就无从
  满足；规则集还支持 `do_not_enforce_on_create`、`strict_required_status_checks_policy`、指定来源 integration_id。
- job 被 `if:` 跳过报 Success（`Using conditions to control job execution` / `Status checks` 文档原句：
  "A job that is skipped will report its status as 'Success'. It will not prevent a pull request from merging, even if
  it is a required check."；`About protected branches` 也写 required status checks 必须为
  `successful` / `skipped` / `neutral`）。

**本仓库当前实证**：

- 纯文档 PR 的 head `2e093e0744...`（run `49846607172`，`event=pull_request`）：`check-runs` `total_count:1`，只有
  `invariants`；`gh run list --commit 2e093e074...` 也只有 `invariants` 一条。`coverage`/`windows` **根本没有
  check 对象**（不是成功、不是 skipped，是不存在）→ 若设为 required，PR 合并框会永远显示 Expected / Waiting for
  status to be reported，**不会自动成功、不会超时放行**。
- 纯文档合并 commit `5e5b881a1` 同样只有 `invariants` 一个 check-run。
- 不是只有 `doc/**`：`sdk-coverage`/`sdk-windows` paths 也不含 `README.md`、`GLOSSARY.md`、`LICENSE`、`music/**`、
  `.gitignore` 等；`sdk-coverage.yml` 不含 `sdk-windows.yml`（反之亦然）；`invariants.yml` 的 paths 不含另外两条
  workflow 文件、`licenses/**`、`music/**`、`installer/**`、根 README 等。

### 1.4 逐方案可用性判断（要求：明确可用 / 不可用 + 依据）

| # | 方案 | 可用性 | 依据 / 代价 / 备注 |
|---|---|---|---|
| 1 | 把 `coverage`、`windows` 直接设为 required（保持现状 paths） | **不可用（会卡死）** | path 过滤跳过整条 workflow → 无 check 上报 → Pending；官方两处文档（§1.3）直接给 "Avoid requiring workflows that can be skipped"。 |
| 2 | 只把 `invariants` 设为 required（保持现状 paths） | **不可用（仍有缺口）** | 纯文档 PR 会过（已实测触发），但 50 个 tracked 文件不在 paths（§0.4 分解），只改 README/music/licenses/installer/其它 workflow 的 PR 没有任何 check → Pending。 |
| 3 | `invariants` 的 `pull_request` **去掉 `paths`**（可保留 push paths），设为 required | **可用（推荐的最低成本形态）** | workflow 每次 PR 都创建，job `invariants` 总上报；实测整 run ~21–22 s（doc-only 10 步中的 5 个，含 checkout）；审计本体 ~0.5 s；不触发构建；仍须确保 `on.pull_request` 存在；push 可继续按 paths 控制。 |
| 4 | `invariants` 改成「workflow 总是触发 + job 内 `if:` 判断是否相关」 | 可用但不必要 | 若 job 在无关 PR 上被 `if:` 跳过，按官方语义报 Success（不阻塞）；但 `invariants` 本身只要 0.5 s，直接无条件跑更简单、避免 `if` 表达式误写导致永远 skip。 |
| 5 | 两条主 workflow 改成 `pull_request` 无 paths，用 job 级 `if:` / changed-files 检测作业决定是否跑重活；仍 required `coverage`/`windows` | **可用（成本更高，需改 workflow）** | workflow 每次 PR 都会创建；job 级跳过报 Success 不阻塞；需要注意：① 重活 job 自身加 `if:` 后在文档 PR 上显示 skipped（Success）；② 若用 `needs` 依赖，必须 `if: always()` 聚合门并显式失败，否则上游红时下游 skipped 可能不拦（官方表格第三行）；③ 变更检测失败必须 fail-closed（不能默认「无代码改动」）；④ 文档 PR 仍会产生两次 workflow run（排队/启动 ~数十秒，vs 构建 0）。 |
| 6 | 折中：只把 `invariants` 补齐 paths 覆盖率（把 `README.md`/`music/**` 等全部 tracked 文件纳入）并 required | 勉强可用但脆弱 | 需要穷举全部 tracked 文件的模式；将来新增根文件又漏；官方语义仍是「被 path 过滤跳过的 workflow 对应 checks 滞留 Pending」。如果用 `paths-ignore` 替代也会在「改动全部命中忽略清单」时跳过（例如本仓无任何 pattern 能保证永不为空）。不如直接去掉 `pull_request.paths`。 |
| 7 | 把 `doc/**` / `docs/**` 加进 `sdk-coverage`/`sdk-windows` paths | 不可取（且不根治） | 仍然漏 README/music 等；且文档 PR 会触发 ~16m（Linux，热） + ~5.5m（Windows 热，冷 24m）全量构建；不满足成本约束。 |
| 8 | ruleset「Require workflows to pass before merging」（`workflows` 规则） | **本仓库不可用（个人账号）**；组织仓库可用但有约束 | 官方 `Available rules for rulesets`：Ruleset workflows 可在 **organization 或 enterprise level** 配置；触发只支持 `pull_request`、`pull_request_target`、`merge_group`；**忽略 `branches`/`paths` 等所有 filters，总是触发**；会拦截直接 push，因此只能用于「所有改动走 PR」的分支；且仅当 `on:` 含上述事件。备注：REST repo rulesets 文档列出 `workflows` rule schema（`parameters.workflows[{path,ref,repository_id,sha}]`、`do_not_enforce_on_create`），但本仓 owner 是 User，无组织级 ruleset；**未在仓库上实测创建**（见 §5 推断）。 |
| 9 | required status checks 列表留空（只保留其它保护） | **可用（无 CI 门禁）** | branch protection 的 `required_status_checks: null`，或 ruleset 不加 `required_status_checks` 规则；仍可要求 PR review / conversation resolution / linear history / 禁 force push / restrict deletions / 签 commit 等。代价：CI 红不拦合并（维持当前实际效果）。 |
| 10 | `workflow_dispatch` 手动补跑让 required check 过 | **不可用** | 官方：`workflow_dispatch` 触发的 job checks 不出现在 PR checks 且不满足 required。 |
| 11 | 另建一个 always-run workflow，故意用同名 job `coverage`/`windows` 补报 | **不推荐** | 官方：job 名跨 workflows 重复会造成 status check 歧义并可能阻塞合并；维护双真相源。 |

> **推断/建议（不在本票裁决）**：若只能选一个 required check，选 **`invariants` + 去掉其 `pull_request.paths`**（`push` 的
> paths 可保留）；若要把端到端构建也变成必需检查，按方案 5 重构两条主 workflow 并单独验收 docs-only / code-only /
> 分类器失败三类 PR；不要采用方案 1/2/7/10。

### 1.5 branch protection vs repository ruleset 能力差异（Free 公开仓库）

来源：
- https://docs.github.com/en/repositories/configuring-branches-and-merges-in-your-repository/managing-rulesets/about-rulesets
- https://docs.github.com/en/repositories/configuring-branches-and-merges-in-your-repository/managing-protected-branches/about-protected-branches
- https://docs.github.com/en/repositories/configuring-branches-and-merges-in-your-repository/managing-rulesets/available-rules-for-rulesets
- https://docs.github.com/en/rest/branches/branch-protection
- https://docs.github.com/en/rest/repos/rules
- https://docs.github.com/en/repositories/configuring-branches-and-merges-in-your-repository/configuring-pull-request-merges/managing-a-merge-queue

| 能力 | branch protection | repository ruleset | 本仓库可用性（Free public、User owner） |
|---|---|---|---|
| 计划门槛 | public 仓库 GitHub Free / Free org 可用；private 需 Pro/Team/Enterprise | public 仓库 GitHub Free / Free org 可用；private 需 Pro/Team/Enterprise（push rulesets 另有 Team 限制） | 两者都可用 |
| required status checks | `required_status_checks.checks[{context,app_id}]`（`contexts` 已弃用保留兼容），`strict` | `required_status_checks` rule：`required_status_checks[{context,integration_id}]`、`strict_required_status_checks_policy`、`do_not_enforce_on_create` | 可用；但受 §1.3 path 跳过限制 |
| required PR reviews | `required_pull_request_reviews`：`required_approving_review_count`（1–6）、`dismiss_stale_reviews`、`require_code_owner_reviews`、`require_last_push_approval`、`dismissal_restrictions`（仅组织仓库）、`bypass_pull_request_allowances` | `pull_request` rule：`required_approving_review_count`、`dismiss_stale_reviews_on_push`、`require_code_owner_review`、`require_last_push_approval`、`allowed_merge_methods`、`dismissal_restriction`、`required_reviewers`（团队；**user-owned 仓库不可用**） | 可用；`required_reviewers`（团队）不可用；本仓库无组织 |
| dismiss stale | `dismiss_stale_reviews` | `pull_request.dismiss_stale_reviews_on_push` | 可用 |
| conversation resolution | `required_conversation_resolution` | `pull_request.required_review_thread_resolution` | 可用 |
| linear history | `required_linear_history`（仓库须允许 squash 或 rebase merge） | `required_linear_history` rule | 可用；本仓三种 merge 都允许 |
| bypass | `enforce_admins` 控制管理员是否受约束（默认不受）；`bypass_pull_request_allowances`；`restrictions`（谁可 push，仅 org 仓库） | `bypass_actors`（`Integration`/`RepositoryRole`/`Team`/`User`/`DeployKey`；`OrganizationAdmin` 不适用个人仓库）；`bypass_mode: always/pull_request/exempt`；最多 75 条 ruleset/仓库 | ruleset 的 bypass 更灵活；个人仓库可用 User/RepositoryRole/Integration 等 |
| enforcement / 多条规则 | 每条分支模式只能有 1 条规则 | 多条 ruleset 可同时作用；`active`/`disabled`/`evaluate`（evaluate 仅 Enterprise 有 insights，但状态字段存在）；每条可读 | ruleset 可用（`evaluate` 的 insights 仅 Enterprise；无 Enterprise 时实践上只用 active/disabled） |
| merge queue | 「Require merge queue」设置：需要 `merge_group` 事件 | `merge_queue` rule（参数 `merge_method`、`grouping_strategy`、`min/max_entries_to_merge/build`、`min_entries_to_merge_wait_minutes`、`check_response_timeout_minutes`；API 字段见 §1.5 末） | **不可用**：官方 "Pull request merge queues are available in any public repository owned by an organization, or in private repositories owned by organizations using GitHub Enterprise Cloud."；本仓 owner 为个人 User。另当前仓库 `allow_auto_merge:false`。 |
| 其它 | 禁 force push / 禁删 / 要求签 commit / deployments / lock branch | `non_fast_forward`、`deletion`、`required_linear_history`、`required_signatures`、`required_deployments`、`creation/update`、`required_workflows`（org/enterprise）等 | 可用；`required_workflows` 不适用（见 §1.4 #8） |

**REST 只读端点实测（本仓库）**：

| 端点 | 实测结果 | 用途 |
|---|---|---|
| `GET /repos/{owner}/{repo}/branches/{branch}/protection` | 404 `Branch not protected` | 读/确认分支保护；对应写 `PUT /repos/.../branches/{branch}/protection`（需 `Administration: write`） |
| `GET /repos/{owner}/{repo}/branches/{branch}/protection/required_status_checks` | 需先有保护（当前 404） | 读必需检查；写 `PATCH /repos/.../branches/{branch}/protection/required_status_checks`（body：`strict`、`contexts` 已弃用、`checks:[{context,app_id}]`） |
| `GET /repos/{owner}/{repo}/branches/{branch}` | `protected:false`、`protection.enabled:false`、`required_status_checks.{checks,contexts}:[]` | 快速读保护标志 |
| `GET /repos/{owner}/{repo}/rulesets` | `[]` | 读所有 ruleset；读单条 `GET /rulesets/{ruleset_id}`；写 `POST /rulesets`、`PUT /rulesets/{ruleset_id}`（`Administration: write`） |
| `GET /repos/{owner}/{repo}/rules/branches/{branch}` | `[]` | 读所有生效规则（不含 evaluate/disabled）；分支不必存在 |
| `GET /repos/{owner}/{repo}/rulesets/rule-suites`（及 `/{id}`） | 未调用（目前无规则） | 规则评估审计（可读 `rule_evaluations`） |

**ruleset 创建/更新请求体关键字段**（`POST/PUT /repos/{owner}/{repo}/rulesets`；摘录官方 schema）：

- 顶层：`name`（必填）、`enforcement`（`active`/`disabled`/`evaluate`；Create 必填）、`target`（`branch`/`tag`/`push`，默认 `branch`）、
  `conditions.ref_name.{include,exclude}`（支持 `~DEFAULT_BRANCH`、`~ALL` 与 fnmatch 模式）、`bypass_actors[]`（`actor_id`、
  `actor_type`、`bypass_mode`）、`rules[]`。
- 本票相关 rule 的 `type` 与参数（精确字段名）：
  - `required_status_checks`：`parameters.required_status_checks[{context, integration_id}]`（`Required`）、
    `parameters.strict_required_status_checks_policy`（`Required`）、`parameters.do_not_enforce_on_create`（可选）。
  - `pull_request`：`parameters.required_approving_review_count`、`dismiss_stale_reviews_on_push`、`require_code_owner_review`、
    `require_last_push_approval`、`required_review_thread_resolution`、`allowed_merge_methods[]`、`required_reviewers[]`（团队）、
    `dismissal_restriction`。
  - `workflows`（"Require workflows to pass before merging"，文档说明 org/enterprise 级）：`parameters.workflows[{path, ref,
    repository_id, sha?}]`、`parameters.do_not_enforce_on_create`。
  - `non_fast_forward`、`deletion`、`required_linear_history`、`required_signatures`、`required_deployments`。
  - `merge_queue`：`merge_method`、`grouping_strategy`（`ALLGREEN`/`HEADGREEN`）、`min/max_entries_to_build/merge`、
    `min_entries_to_merge_wait_minutes`、`check_response_timeout_minutes`（均 `Required`；但功能受 plan/org 限制，本仓不可用）。
- branch protection 更新另一个入口：`PUT /repos/{owner}/{repo}/branches/{branch}/protection`（`Administration: write`）必填
  `required_status_checks`、`enforce_admins`、`required_pull_request_reviews`、`restrictions`（可为 `null`），可选
  `required_linear_history`、`required_conversation_resolution`、`block_creations`、`lock_branch`、`allow_fork_syncing`、
  `allow_force_pushes`、`allow_deletions` 等；`restrictions`/`dismissal_restrictions` 仅组织仓库可用。

> 只读确认：本次未调用任何 `PUT/POST/PATCH/DELETE` 设置接口。

---

## 2. 审计脚本扩项底盘

### 2.1 `scripts/audit_invariants.py` 结构（当前 master）

- 设计约束（脚本 `:9-13`）：不引入第二真相源（期望值从文档/源码读）、**只读**、**纯标准库**、`--ctest` 可选
  （需要已配置的 `build/`，只跑 `ctest -N`，不执行用例）。导入仅 `argparse, os, re, subprocess, sys, pathlib`（`:22-27`）。
- 状态与输出：全局 `failures: list[str]`、`notes: list[str]`（`:41-42`）；`ok(label, value)` 追加 `[ok]`（`:45-46`）；
  **`bad(label, expected, actual)` 追加 `[FAIL]`（`:49-50`；没有名为 `fail()` 的函数）**；`read()`（`:53-54`）、
  `section()`（`:57-68`）。
- **12 个常驻审计函数**（`main()` `:585-596` 逐个调用）：`audit_criteria`（`:92`，读 `doc/app-ui-spec.md` §9.7.2）、
  `audit_anchors`（`:166`，`app/tests/AppUiTests.cpp` `kAnchors`）、`audit_command_port`（`:178`，`app/playerport.h`）、
  `audit_abi`（`:186`，`sdk/include/soundbridge/version.h`）、`audit_app_ui_ports`（`:194`，`playerport.h`）、
  `audit_formats`（`:210`，`ExtractorFactory.cpp`/`ExtractorHelper.hpp`/`test_media_coverage.cpp`）、
  **`audit_coverage_gate`（`:260`）**、`audit_error_text`（`:371`）、`audit_unreported_codes`（`:406`）、
  `audit_trace_guard`（`:460`）、`audit_error_codes`（`:484`）、`audit_metrics`（`:521`）。
- 可选 `audit_ctest()`（`:293-305`）：`build = ROOT / "build"`；不存在 → `notes.append("  [skip] ctest：build/ 不存在")` 且
  不失败；存在则 `subprocess.run(["ctest","-N"], cwd=str(build), capture_output=True, text=True, errors="replace")`；
  正则 `Total Tests:\s*(\d+)` 匹配不到 → `[FAIL] ctest -N 未给出 Total Tests（build/ 是否已配置？）`；匹配到只
  `ok("ctest 目标", m.group(1))`。**注意：它只验证 `ctest -N` 能输出 Total Tests，不校验数字是否等于 15，也不核对
  目标名/属性**（当前 `[ok] ctest 目标: 15` 是观测值不是门禁断言）。
- `main()`（`:580-611`）：`--ctest` 开关（`:582`）；12 项后按 `args.ctest` 调 `audit_ctest()`（`:597-598`）；打印后
  `if failures: ... return 1`（`:604-609`）否则 `return 0`（`:611`）；`sys.exit(main())`（`:615`）。
- 本次本机运行 `python scripts/audit_invariants.py --ctest`：exit 0，全部 `[ok]`，末行 `[ok] ctest 目标: 15` /
  `全部一致`。

### 2.2 `--ctest` 的时序：configure 之后、build 之前，`CTestTestfile.cmake` 是否可读？

**是。已用全新临时 configure 验证（不依赖旧 `build/`）**：

- 在 `.workbuddy/tmp/wayfinder-chart-20261217/mapA/cfgprobe` 执行
  `cmake -S . -B <cfgprobe> -DCMAKE_BUILD_TYPE=Debug -DCMAKE_TOOLCHAIN_FILE=.../toolchain.windows_x86_64_mingw.cmake -G "MinGW Makefiles"`
  → 成功（12.9 s 配置 + 1.4 s 生成），**未执行任何 build**，`cfgprobe/sdk/test/*.exe` 与 `cfgprobe/app/*.exe` 均不存在。
- 生成物已存在且可读：`<build>/CTestTestfile.cmake`、`<build>/sdk/test/CTestTestfile.cmake`（含 14 个测试的
  `add_test(...)` / `set_tests_properties(... TIMEOUT "60" ENVIRONMENT "LD_LIBRARY_PATH=" WORKING_DIRECTORY ... _BACKTRACE_TRIPLES ...)`）、
  `<build>/app/CTestTestfile.cmake`（`sdk_app_ui_tests`）。
- 在该未构建目录直接执行 `ctest --test-dir <cfgprobe> --show-only=json-v1` → **exit 0**，JSON 含 15 个 `tests`，
  每个有 `name`、`command`（完整 argv 数组）、`properties`（`TIMEOUT` 数值、`ENVIRONMENT` 数组、`WORKING_DIRECTORY` 等）。
  例：
  - `sdk_media_smoke`：`TIMEOUT=60.0`，command 含 `SB_MEDIA_DIR=D:/workspace/SoundBridge/sdk/../music`、`TestSdkSuite.exe`、`media`；
  - `sdk_unit_tests`：`TIMEOUT=180.0`，command 含 `SB_MEDIA_DIR=...`、`UnitTests.exe`、`-tse=...`；
  - `sdk_app_ui_tests`：`TIMEOUT=120.0`，properties `ENVIRONMENT=['QT_QPA_PLATFORM=offscreen','SDL_AUDIODRIVER=dummy','LD_LIBRARY_PATH=...']`。
- 两条主 workflow 的实际执行位置：`sdk-coverage.yml` 在 `Configure coverage build`（`:88-89`）之后、`Build coverage target`
  （`:97-98`）之前；`sdk-windows.yml` 在 Setup（配置根工程 `setup_windows_env.ps1:211-218`）与 `Export PATH for later steps`
  （`:131-139`，把 `cmake-3.31.6-windows-x86_64\bin` 加入 PATH）之后、`Build`（`:166-170`）之前。两条主 workflow 的
  `ctest` 在 PATH 上（Linux `scripts/coverage/run_linux.sh:29` 也直接调 `ctest`；Windows `sdk-windows.yml:181` 用
  `CMAKE_BIN\ctest.exe`，且 Export PATH 已导出）。`invariants.yml` 无 `build/`，不跑 `--ctest`（`:49-52` 注释明确）。
- 结论：**在 `--ctest` 步里读取 `ctest --show-only=json-v1` 完全可行**；`ctest` 版本本机/Windows CI 为 3.31.6
  （Windows run `49816609022` 日志 `cmake version 3.31.6`）；Linux runner 的 ctest 在 coverage run 中已实际执行
  `ctest -R sdk_` 成功（`scripts/coverage/run_linux.sh:29`），但具体版本未在该日志打印（推断为 Ubuntu 24.04 预装
  CMake 3.28+，支持 `--show-only=json-v1`；该开关为 CMake 3.17+ 能力）。

### 2.3 三种证据读取方式的可行性与误报面

| 方式 | 可行性 | 误报/脆弱点 | 建议 |
|---|---|---|---|
| `ctest --show-only=json-v1`（cwd=build 或 `--test-dir build`） | **高**。已配置未构建即可用；结构化 JSON；包含 properties 与完整 command argv；两端可用；不执行用例 | ① 需要 `ctest` 在 PATH 且 `build/` 已 configure（当前 `--ctest` 已有同一前置）；② 不同 CMake 版本 property 类型/字段顺序可能微调（TIMEOUT 实测为 float `60.0`；代码应按 float 比较/容忍 `"60"`/`60.0`）；③ JSON 输出是进程 stdout，Windows 中文/路径编码需显式 `encoding="utf-8", errors="replace"`（CI 已设 `PYTHONUTF8=1`，但脚本应从稳）；④ 只反映**当前 build 目录的配置结果**：本地若改了 CMakeLists 未重新 configure 会读到旧值（CI 每轮 fresh configure；`invariants.yml` 不跑此项，那里若要静态检查需另议）；⑤ command 中 `SB_MEDIA_DIR=` 可能被实现为 `ENVIRONMENT` property 而非 `cmake -E env` 参数（当前是参数），检查应同时看 command 与 ENVIRONMENT | **首选**；新审计项放在 `--ctest` 分支内（只有配置后才有意义） |
| 直接解析 `build/sdk/test/CTestTestfile.cmake` / `build/app/CTestTestfile.cmake` | 中。文件 configure 后已生成且可读；本次实测存在并可 grep 到 `set_tests_properties(... TIMEOUT "60")` | ① CMake 生成格式不是稳定 API（多行参数、带引号/转义、`_BACKTRACE_TRIPLES` 混在 properties 里）；② 路径/换行随生成器变化；③ 需要自己写 CMake 语法级（括号/引号/转义）解析，容易漏 `foreach` 生成的 4 个 badinput 名称；④ 仍依赖已配置 `build/` | 不推荐替代 JSON；仅在「不想起 ctest 子进程」时作为备选 |
| 正则扫 `sdk/test/CMakeLists.txt`（+ `app/CMakeLists.txt`） | 低-中。无需 build（可在默认模式/`invariants.yml` 跑），但只看到源码文本 | ① 注释里大量同名文字（如 `# ... TIMEOUT 60`、`# ... SB_MEDIA_DIR`、#567 注记），不去注释必假阳性；② 4 个 badinput 目标由 `foreach` + 变量拼接（`:252-263`），静态正则拿不到展开后的 4 个目标名与最终属性（除非自己求值变量）；③ `TIMEOUT` 可能与 `set_tests_properties` 分行、写成变量或后续被覆盖，正则只看字面会漏/误报；④ 容易把测试代码字符串（如 `skipCase`）误当配置。**结论：不能作为属性门禁的可靠唯一证据**；若必须覆盖无 build 场景，只适合窄断言（例如「存在 `SB_MEDIA_DIR=${SB_MEDIA_DIR}` 注入行」），且应明确它只是源码形态而非展开值 | 不推荐作为主证据；`--ctest` 场景一律用 JSON |

### 2.4 可机械守卫的候选与当前真值

**当前 15 个 ctest 目标属性表（来自全新 configure + `ctest --show-only=json-v1`；与旧 `build/` 的 `ctest -N` 名称一致）**：

| # | 测试名 | 注册处 | TIMEOUT（实测） | command 是否含 `SB_MEDIA_DIR=` | 其它关键属性 |
|---:|---|---|---:|---|---|
| 1 | `sdk_core_tests` | `sdk/test/CMakeLists.txt:80-87` | 60 | 否 | TestSdkSuite；ENVIRONMENT `LD_LIBRARY_PATH=` |
| 2 | `sdk_resample_tests` | `:89-96` | 60 | 否 | TestSdkSuite |
| 3 | `sdk_decode_tests` | `:98-105` | 60 | 否 | TestSdkSuite |
| 4 | `sdk_player_tests` | `:107-114` | 60 | 否 | TestSdkSuite |
| 5 | `sdk_extractor_iso_tests` | `:120-127` | 60 | 否 | TestSdkSuite |
| 6 | `sdk_media_smoke` | `:130-137` | 60 | **是** | TestSdkSuite `media`；`:129` `set(SB_MEDIA_DIR "${SDK_ROOT_DIR}/../music")` |
| 7 | `sdk_extractor_spec_tests` | `:139-146` | 60 | **是** | TestSdkSuite `extractor` |
| 8 | `sdk_unit_tests` | `:236-245` | **180** | **是** | UnitTests；`-tse=BadInput Rejection,...,MusicPlayer Interactive Paths,PublicPlayer Interactive Paths` |
| 9 | `sdk_badinput_rejection_tests` | `:252-263`（foreach，展开 `BadInput Rejection`） | 60 | **是** | UnitTests `-ts=BadInput Rejection` |
| 10 | `sdk_badinput_frames_tests` | 同上（`BadInput Frames`） | 60 | **是** | UnitTests `-ts=BadInput Frames` |
| 11 | `sdk_badinput_duration_tests` | 同上（`BadInput Duration`） | 60 | **是** | UnitTests `-ts=BadInput Duration` |
| 12 | `sdk_badinput_tags_tests` | 同上（`BadInput Tags`） | 60 | **是** | UnitTests `-ts=BadInput Tags` |
| 13 | `sdk_streaming_tests` | `:265-274` | **180** | **是** | UnitTests `-ts=StreamingBudget` |
| 14 | `sdk_interaction_tests` | `:276-286` | **180** | **是** | UnitTests `-ts=MusicPlayer Interactive Paths,PublicPlayer Interactive Paths` |
| 15 | `sdk_app_ui_tests` | `app/CMakeLists.txt:124-129` | **120**（`:127`） | 否（无此注入） | AppUiTests；`ENVIRONMENT` 含 `QT_QPA_PLATFORM=offscreen`、`SDL_AUDIODRIVER=dummy`（`:128`） |

汇总真值：TIMEOUT = **7 个 legacy 全 60**；**4 个 badinput 全 60**；**`sdk_unit_tests`/`sdk_streaming_tests`/`sdk_interaction_tests` 各 180**；
**`sdk_app_ui_tests` 120**；全部 15 个都有显式 TIMEOUT（无默认 1500 兜底）。`SB_MEDIA_DIR=` 命中 **9 个**：2 个 legacy
（media_smoke、extractor_spec_tests）+ 7 个 UnitTests 目标（unit、4 段 badinput、streaming、interaction）；
`core/resample/decode/player/extractor_iso` 5 个 legacy 与 `sdk_app_ui_tests` 不含该变量。
说明：`sdk/test/CMakeLists.txt:75-79` 注释记 2026-12-16 #567 将 7 个 legacy TIMEOUT 1500→60；
`:222-224` 注释记 7 个 UnitTests ctest 目标补 `SB_MEDIA_DIR` 注入、`sdk_app_ui_tests` 不涉及真实媒体路径不改。

**`// env-dep:` 与 ENV 登记现状**：

- tracked 代码 grep `git grep -n "env-dep" -- sdk app .github scripts` → **0 命中**（仅在
  `doc/test-integrity-spec.md:133`（B-4 规则）、`:149`（约定正文）、`:157`（#567 注记）出现）。`sdk/test` 的 3rdparty 不在
  搜索范围内但同样无业务命中。
- 规格 §4.4（`doc/test-integrity-spec.md:146-157`）：表内 ENV-1..3、ENV-5..6 已消除；**ENV-4** 行写
  `test_bad_input.cpp:990`（已漂移，`#567` 注记更正为 `:995`）；实际代码 `grep -n "(ENV-4)"` →
  **`sdk/test/unit/test_bad_input.cpp:995`**：`skipCase("audio device did not start (ENV-4)");`（上方注释 `:993-994` 提
  ENV-4，但不是 `// env-dep:` 形式）。当前活跃 1 处。
- **ENV-7** 仅在 `:157` 的 2026-12-16 #567 纯新增注记里登记（不在 §4.4 表格行内）：`test_player_integration.cpp`
  **29 处**设备能力 `skipCase` = `no usable audio device…` **27** 处 + `device queue never accumulated…` **2** 处；
  注记明确 **当前 `// env-dep:` 0 命中、不做 30 处注释回填、新写法自该注记起遵守、登记缺口不当作行为缺口**。
  实测全部 29 处（`sdk/test/unit/test_player_integration.cpp`，行号）：
  - `no usable audio device`（27）：`:578, :619, :664, :745, :901, :967, :1084, :1131, :1196, :1284, :1325, :1373,
    :1417, :1469, :1510, :1557, :1655, :1722, :1781, :1904, :2021, :2227, :2332, :2386, :2447, :2502, :2571`
    （其中 `:1084` 文案为 `no usable audio device and no error: nothing was observed`）。
  - `device queue never accumulated`（2）：`:1288`、`:1331`。
  - 字符串只在该文件出现（`git grep -n "no usable audio device\|device queue never accumulated" -- sdk/test/unit`
    文件计数：`sdk/test/unit/test_player_integration.cpp` 29 行，无其它文件）。

**可做成审计项的候选（按建议排序）**：

| 候选审计项 | 真源 / 证据读取 | 当前真值 | 建议与误报面 |
|---|---|---|---|
| **A. `audit_ctest_properties()`（合并项，`--ctest` 专用）**：读 `ctest --show-only=json-v1`（cwd=ROOT/build）；断言：① 每个目标有显式 `TIMEOUT`；② TIMEOUT 表（7 legacy=60、4 badinput=60、unit/streaming/interaction=180、app_ui=120；或先只断言「全部显式且≤180」再按策略加精确值）；③ 凡执行 `UnitTests` 的目标，command（或 `ENVIRONMENT`）必须含 `SB_MEDIA_DIR=`（当前 7 个）；legacy 中 `media_smoke`/`extractor_spec_tests` 也必须含（当前 2 个，可按命令参数 `media`/`extractor` 或名称断言）；④ `sdk_app_ui_tests` TIMEOUT=120 且 `ENVIRONMENT` 含 `QT_QPA_PLATFORM=offscreen` 与 `SDL_AUDIODRIVER=dummy`；⑤（可选）名称集合 = 15 个 sdk_* 且数量 15 | `--ctest` 步的 `build/` + ctest JSON；当前真值见上表 | **推荐**。精准值表写进脚本会引入「硬编码基线」——与脚本 `:10-11`「不引入第二真相源」原则有张力；可选择的干净形态是：**只做结构断言**（显式 TIMEOUT、UnitTests 必带 `SB_MEDIA_DIR=`、app_ui 必带 offscreen/dummy 与显式 120）＋把精确 TIMEOUT 表作为策略值并在注记说明；如需跨文件真源，可考虑与规格 §8.3 #567 注记/注释交叉（但注释文字不稳定，不建议）。**误报面**：ctest JSON 的 TIMEOUT 是 float；Windows 反斜杠路径；属性可能从 command 挪到 ENVIRONMENT；本地旧 build 未重配置；`ctest --show-only` 在旧版 CMake 的兼容性。**注意此候选项只在 `--ctest` 分支运行（invariants.yml 不跑）**：属性只在 `sdk/test/CMakeLists.txt` / `app/CMakeLists.txt` 改动时变化，这两处都在两条主 workflow 的 paths 内（`sdk/**`、`app/**`），所以覆盖无缺口。 |
| **B. `audit_ctest_names_count()`（强化现有 `audit_ctest()`）** | JSON 或 `ctest -N` 输出 | 15 个目标名/总数 15（ADR 0017 硬不变量） | 推荐顺带把现有 `audit_ctest()` 从「只打印」升级为断言 Total Tests=15（或 JSON len==15 + 名字集合），但期望值来源要写清：当前脚本不存基线；「15」在 `doc/test-integrity-spec.md:169/383` 等多处写明 `ctest 目标仍 15`，可从文档取或按结构派生（7 legacy + 7 UnitTests + 1 app_ui = 15）。**不要**把这个算成 TestSdkSuite 计数门禁（#568 禁止的是用例/断言计数与 TestSdkSuite/doctest 规模数，`ctest 15` 目标数是既有硬不变量）。误报面：命名变更（如 #367 的 `sdk_all_tests`→`sdk_extractor_iso_tests`）需要同步，属预期。 |
| **C. `audit_env7_guards()`（静态，默认模式可跑）** | 从 `doc/test-integrity-spec.md:157` 的 #567 注记解析三个数（29/27/2），在 `sdk/test/unit/test_player_integration.cpp` 统计两个 `skipCase` 前缀；或只断言「该文件 29 处 + 其它文件 0 处」 | 真值 29=27+2，全部在 `test_player_integration.cpp` | 可作为「登记数 ↔ 代码实际」两源互比（仿 `audit_coverage_gate`）；**误报面**：注记是中文散文，改写措辞/新增 ENV-7 守卫要同步改注记；`skipCase` 文案调整会误报；若未来把设备守卫拆出文件需改解析。价值中等：防止删掉设备守卫导致 CI 偶发红（这些守卫在 `SDL_AUDIODRIVER=dummy` 下不命中）。**注意 #567 把它写成时点注记，不是活的计数表**；若要把它当门禁需先在规格确认它是可漂移声明还是基线。 |
| **D. `// env-dep:` 约定审计（要求注释存在 / 禁止新遗漏）** | `git`/文件扫描 `// env-dep: ENV-<n>` | 全仓 **0 命中**；ENV-4 注释是 `ENV-4` 字样非 `// env-dep:`；ENV-7 无注释 | **当前不建议做成门禁**：① 全仓 0 命中，断言「存在」会立刻红；② 断言「仍为 0」等于把「不回填」制度化，反而阻止 #567 注记说的新写法；③ 要在新增时强制，需 diff/基线（审计脚本只读全仓、无 diff 上下文），或先回填 30 处（#567 明示不做）。最多做成「引用 `ENV-<n>` 必须出现在 §4.4/注记中」的弱静态检查，但当前 0 命中下收益近零。 |
| **E. `TestSdkSuite` / doctest 计数（702/32/3292、9/8/144/143、8 group 等）** | — | — | **明确不设审计项、不作门禁**（`doc/test-integrity-spec.md:383` #568 注记与 #568 D2 已裁）。审计脚本也不应该顺手把 `grep -c "check("` 之类塞进门禁。 |

**审计项总数记账（若落地）**：现为 12 个常驻函数 + 可选 `audit_ctest`；推荐形态是新增 1 个 `audit_ctest_properties()`（A，可顺带
B）→ 审计项 **12 → 13**（若独立拆 B 则 14）；`audit_invariants.py` 头部只声明约束未列数字，但 `doc/test-integrity-spec.md:304`
的 #566 注记写了「审计项 11 → 12」，新增注记应写「12 → 13」并保留原句不动（纯新增）。`audit_ctest` 仍不是 ctest 注册目标
（§4.6「不进 ctest」语义不变）；ctest 目标数仍 15。

---

## 3. 警告面存量（当前 master 复核）

### 3.1 当前编译选项（事实）

| 位置 | 原句（当前 master） | 作用范围 |
|---|---|---|
| `CMakeLists.txt:12-14` | `if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")` / `    add_compile_options(-Werror)` / `endif()` | **根工程及所有 `add_subdirectory`（sdk / app / 测试）的首方目标**；`sdk/3rdparty` 是单独 project，不 include 根 CMakeLists，不受影响。注释 `:8-11` 明确「不新增警告类别」「不改 toolchain/utils」。实测 `build/compile_commands.json` 97/97 条命令均含 `-Werror`（prod 47 / test 37 / app 13，其中 app 含 4 个 autogen TU） |
| `cmake/toolchain/toolchain.linux_x86_64_gcc.cmake:17-18` | `set(CMAKE_C_FLAGS "-Wall")` / `set(CMAKE_CXX_FLAGS "-Wall")` | Linux 首方 + `sdk/3rdparty`（同一 toolchain 被 `sdk-coverage.yml:76` 用于 3rdparty 构建） |
| `cmake/toolchain/toolchain.windows_x86_64_mingw.cmake:30-31` | `set(CMAKE_C_FLAGS "-Wall")` / `set(CMAKE_CXX_FLAGS "-Wall")` | Windows 首方 + 3rdparty（`setup_windows_env.ps1:184/218`） |
| `cmake/utils.cmake:35-49` | Debug `COMMON_FLAGS="-O2 -DEXE_NAME=SoundBridge"`；Release `-O3 ...`；GCC 版本 `>=8.0.0` 追加 `-Wno-format`（`:44`）；最后拼入 `CMAKE_C_FLAGS/CXX_FLAGS`（`:48-49`） | 被根 `CMakeLists.txt:5` 与 `sdk/3rdparty/CMakeLists.txt:5` 双方 include；Linux GCC13 有 `-Wno-format`（MinGW 7.3 不满足 ≥8 故没有） |
| `cmake/toolchain/toolchain.linux_arm_gnueabihf_gcc.cmake:17-18` | `set(CMAKE_C_FLAGS "-Werror ")` / `set(CMAKE_CXX_FLAGS "-Werror")` | ARM 工具链（编译器/prefix 硬编码本机路径 `:13-14,20-21`，不在 CI；无 `-Wall`；不作为 x86 先例） |

> 历史更正：`docs/research/ci-gate-facts.md`（#562 时点 `c3603f7c3`）记「-Werror 只在 ARM toolchain」；
> 2026-12-16 #565 落地（提交 `dc1db2a7e`「fix(ci): 测试与门禁收口落地（#561 / 落地票 #569）」）后，根
> `CMakeLists.txt:12-14` 已有首方 `-Werror`，两套正式 toolchain 仍无。`-Wextra` 尚未加入。

### 3.2 CI 实测基线（当前 master）

**Linux `sdk-coverage`，run `49816608988`（master `6f23f38b4`，2026-12-16，日志 24,347 行）**：

- `Build 3rdparty deps` 步（日志 1223–22916 附近）：`grep 'warning:'` **229 行** = **228 条编译器 warning 行** +
  1 条 FFmpeg configure 输出 `warning: skipping optional Message Passing Interface (MPI) library.`。按文件 top：
  `h264idct_template.c` 145、`svq1enc.c` 12、`dashenc.c` 7、`h264_loopfilter.c` 7、`sinkhandle.hpp` 5、
  `wchar_from_mb.hpp` 4、`smoothstreamingenc.c` 4、`aacps.c` 4、`hevcdec.c` 4、`jrevdct.c` 4、`block.c` 3 …
  类别 top：`-Warray-bounds=` 132、`-Warray-parameter=` 31、`-Wformat-truncation=` 20、`-Wstringop-overread` 13、
  `-Wstringop-overflow=` 9、`-Wpessimizing-move` 5、`-Wuninitialized` 4、`-Wmisleading-indentation` 4 …（全为第三方源码）。
- **项目构建（`Configure coverage build`/`Audit`/`Build coverage target`）0 条 `warning:`**（`-Werror` 清存量后；
  #562 时点的 11 条项目侧 warning 已消失）。日志 `Audit invariants (static, gate)` 步（`sdk-coverage.yml:94-95`）
  显示全部 `[ok]` + `ctest 目标: 15`，耗时约 0.68 s。
- 对照 #562 快照：第三方编译器 warning **仍是 228 行**（按 `warning:` 总行数口径多 1 条 configure 文本，故 229），
  缓存 key 结论见 §3.4，均仍成立（第三方字节级内容未变，项目侧 0 行）。

**Windows `sdk-windows`，run `49816609022`（master `6f23f38b4`，2026-12-16，日志 875 行）**：

- 3rdparty 命中缓存（未重编）；`Build` 后 **0 条编译器 warning**（`grep -c 'warning:'` = 0；`grep -ci 'warning'` 的
  19 条全是 Node `DeprecationWarning`、CMake `Deprecation Warning`/`Warning at cmake/utils.cmake:42` 等非编译器告警）。
  #562 时点的 Windows 项目侧 13 条 `-Wall` warning（`HttpMocks.hpp`/`test_resample_formats.cpp`/`doctest.h`）已清零。

**本机 MinGW 7.3.0 基线**：`python scripts/audit_invariants.py --ctest` 全绿；用 `build/compile_commands.json`
97 条命令跑基线 `-fsyntax-only -Wno-error` → **0 条 warning**（与 CI 两端一致）。

### 3.3 第三方 228 行与缓存 key 复核

- **228 行第三方 warning**：仍成立（§3.2；Linux run `49816608988` 228 条编译器 warning；原因是两套正式
  toolchain 仍只有 `-Wall`，未加 `-Werror`/`-Wextra`，且根 `CMakeLists.txt` 的 `-Werror` 不进 `sdk/3rdparty`
  独立 project）。
- **Windows 3rdparty 缓存 key**：`sdk-windows.yml:96`（restore）与 `:223`（save）的 `key: 3rdparty-win-${{ hashFiles(
  'sdk/3rdparty/CMakeLists.txt', 'sdk/3rdparty/build_option.cmake', 'cmake/toolchain/toolchain.windows_x86_64_mingw.cmake',
  'sdk/3rdparty/ffmpeg-4.4.4/build.sh', 'sdk/3rdparty/boost_1_81_0/windows_build.bat', 'sdk/3rdparty/boost_1_81_0/bootstrap.bat',
  'scripts/setup_windows_env.ps1') }}`；`release-windows.yml:133,189` 同清单（前缀 `3rdparty-rel-win-`）。
  **`cmake/toolchain/toolchain.windows_x86_64_mingw.cmake` 与 `scripts/setup_windows_env.ps1` 都在 key 里**，
  改其一 → 缓存 miss → 重新源码构建（`sdk-windows.yml:8-9` 注释冷缓存约 24m05s；脚本自述首次 40~70 分钟）。
  根 `CMakeLists.txt` **不在**该 key 内，`sdk/3rdparty` 也不 include 它 → 根处加 `-Wextra` 不影响 Windows 缓存。
- Linux workflow 不缓存 3rdparty（每轮 `Build 3rdparty deps`），`sdk-coverage.yml:72-76` 用同一
  `toolchain.linux_x86_64_gcc.cmake` 编 3rdparty：改该 toolchain 的 flags 会同时作用于第三方。

### 3.4 首方 `-Wextra` 存量实测

**方法 A（MinGW 7.3.0，全部 97 条 `compile_commands.json` TU，完整）**：
对每个条目把 `-o <obj> -c` 去掉、追加 `-fsyntax-only -Wno-error`（基线）与 `-fsyntax-only -Wextra -Wno-error`
（实验），cwd 取条目 `directory`、不改任何输出文件；两轮各 97 TU。结果：

- 基线（仅 `-Wall`）：**0 条 warning**（与 `-Werror` 已绿一致）。
- 加 `-Wextra`：**11 条 warning**，7 个文件，全部为 `-Wextra` 引入（基线没有）：

| # | 文件:行:列 | 告警 |
|---:|---|---|
| 1 | `sdk/MusicPlayer.cpp:478:54` | `unused parameter 'musicPath' [-Wunused-parameter]` |
| 2 | `sdk/audio/device/AudioDevice.cpp:88:63` | `unused parameter 'devList' [-Wunused-parameter]` |
| 3 | `sdk/audio/device/AudioDevice.cpp:94:46` | `unused parameter 'id' [-Wunused-parameter]` |
| 4 | `sdk/audio/resample/AudioResample.cpp:100:34` | `unused parameter 'avcl' [-Wunused-parameter]` |
| 5 | `sdk/audio/decode/AudioDecode.cpp:90:34` | `unused parameter 'avcl' [-Wunused-parameter]` |
| 6 | `sdk/extractor/asf/ASFExtractor.cpp:676:59` | `unused parameter 'stOffset' [-Wunused-parameter]` |
| 7 | `sdk/extractor/asf/ASFExtractor.cpp:676:86` | `unused parameter 'dataPacket' [-Wunused-parameter]` |
| 8 | `sdk/extractor/asf/ASFExtractor.cpp:901:49` | `unused parameter 'stOffset' [-Wunused-parameter]` |
| 9 | `sdk/extractor/asf/ASFExtractor.cpp:901:72` | `unused parameter 'indexObj' [-Wunused-parameter]` |
| 10 | `sdk/extractor/mp3/ID3.cpp:890:59` | `unused parameter 'mime' [-Wunused-parameter]` |
| 11 | `sdk/test/TestSdkSuite.cpp:947:51` | `comparison of unsigned expression >= 0 is always true [-Wtype-limits]` |

分布：`-Wunused-parameter` **10**（生产 10 条，位于 6 个生产文件：MusicPlayer 1、AudioDevice 2、AudioResample 1、
AudioDecode 1、ASFExtractor 4、ID3 1）+ `-Wtype-limits` **1**（测试 `sdk/test/TestSdkSuite.cpp` 947，legacy 套件）。
其余 90 个 TU 0 条；app 侧 0 条；测试侧除 `TestSdkSuite.cpp:947` 外 0 条。

**方法 B（Linux GCC 13.3.0，WSL Ubuntu-24.04，`-fsyntax-only -Wextra -Wno-error`）**：

- 覆盖范围：按 `compile_commands.json` 中 **全部 83 个非 app 的 SDK 首方源 TU**（`sdk/**` 生产 + `sdk/test/**` 测试；
  另有 9 个 app 源 TU + 4 个 autogen TU 未在本地 Linux 复测）。手册 include 列表取自 CMake 编译命令的 include 路径
  （sdk 内部目录 + boost/ffmpeg/flac/SDL/g3log/g3sinks/zlib/ogg/vorbis 源码头）；为绕开 WSL `/mnt/d` 大小写不敏感导致
  FFmpeg 顶层 `VERSION` 文件遮蔽 `<version>` 的问题，把 ffmpeg 公共头目录复制到 WSL 原生 `/tmp` 暂存；补 `-include assert.h
  -include unistd.h`（WSL 9p 下 boost 的 `__assert_fail` 解析问题）；ogg `config_types.h` 用已安装 dist 头暂存（与 Linux
  configure 生成内容同源）。**这不是真实 CMake Linux 构建**，是手工 CLI 探针（与 #562 本机探针方法同量级，但不是 CI 产物）。
- 结果：83 个 SDK TU **全部 `rc=0`**、无 error；warning 为**与 MinGW 完全相同的 11 条**（同 7 个文件、同行号、同类别：
  `MusicPlayer.cpp:478`、`AudioDevice.cpp:88/94`、`AudioResample.cpp:100`、`AudioDecode.cpp:90`、`ASFExtractor.cpp:676/676/901/901`、
  `ID3.cpp:890`、`TestSdkSuite.cpp:947`），**0 条 GCC13 额外类别**（如 `-Wmissing-field-initializers`/`-Wsign-compare` 在首方未出现）。
- app 9 个源 TU：Linux 本地未测（WSL 无 Qt5 头，`QColor` 等找不到）；MinGW 7.3 下这 9 个 TU 为 **0 条**。**推断** Linux
  下 app `-Wextra` 也接近 0，但未经 CI 实测（真实 CI 的 `sdk-coverage` 用 Ubuntu Qt5 编译 app；加 `-Wextra` 后以
  CI 结果为准）。
- 结论：首方 `-Wextra` 存量估计为 **11 条 / 7 文件**（Linux 83/83 SDK TU 实测 + MinGW 97/97 实测；app Linux 未测但
  MinGW 为 0），集中在「未用形参」与 1 条无符号 `>= 0` 恒真。修复面小（10 处去掉参数名/`Q_UNUSED` 等价、1 处改判据写法），
  但注意 `TestSdkSuite.cpp` 属 legacy 测试文件（#567/#568 触碰纪律）。

### 3.5 `-Werror` / `-Wextra` 对 toolchain、第三方与缓存 key 的影响

| 改法 | 第三方（228 行） | 首方 | Windows 3rdparty 缓存 key | 结论 |
|---|---|---|---|---|
| 加在 `toolchain.linux_x86_64_gcc.cmake` 的 `-Wall` 旁（`-Wextra` 或 `-Werror`） | `Build 3rdparty deps` 复用同一 toolchain（`sdk-coverage.yml:76`）→ 若 `-Werror` 直接撞 228 行红；若仅 `-Wextra` 会多出一批第三方告警噪声 | 生效 | 不影响（Linux 不缓存） | **不推荐**；违反 #565 D4「不改 toolchain」 |
| 加在 `toolchain.windows_x86_64_mingw.cmake` | 3rdparty 源码重编时同样受影响 | 生效 | **key 含该文件**（`sdk-windows.yml:96,223`、`release-windows.yml:133,189`）→ 缓存失效、重走冷构建（约 24 分钟起） | **禁止**（#565 D4 明确不改） |
| 仅加在根 `CMakeLists.txt:12-14`（`GNU|Clang` 首方） | 不影响：`sdk/3rdparty` 独立 project，不用根 CMakeLists；仍只有 `-Wall` → 228 行不变 | 生效（sdk/app/测试全部） | 根 `CMakeLists.txt` 不在 key 内 → 缓存不失效 | **唯一合理落点**（与 #565 D4 已选的 `-Werror` 落点相同）；若加 `-Wextra` 需推翻 D4「不新增警告类别」一句并写新裁决 |

### 3.6 四档方案对比（含改动面、存量、代价）

| 档位 | 改动 | 存量需清 | 门禁强度 | 代价 / 风险 | 判断 |
|---|---|---:|---|---|---|
| **0. 维持现状** | 无（保留现有首方 `-Wall` + `-Werror`，见 `CMakeLists.txt:12-14`） | 0（现行基线两端 CI 绿） | `-Wall` 类告警全部 CI 红；`-Wextra` 类（未用形参、type-limits、缺字段初始化等）不拦 | 0；不触碰 #565 D4 任一条；`-Wextra` 存量不会自愈 | 默认档；若本图只做「门禁硬化」但不决定扩警告面，维持 |
| **1. 仅首方 `-Wextra` 非致命** | 根 `CMakeLists.txt:12-14` 加 `-Wextra`；但全局 `-Werror` 会把新告警变红，必须同时加 `-Wno-error=unused-parameter -Wno-error=type-limits`（或撤掉全局 `-Werror`） | 0（告警只打印不失败） | 弱：只有 `-Wall` 仍致命；这两类新告警即使新增代码也不拦（如果你用 `-Wno-error=` 豁免） | 改 1 文件 1-2 行；CI 日志增噪；若撤 `-Werror` 会丢现有保护；仍需新裁决（新类别）；收益低 | **不推荐**（半吊子：既违背 D4「不新增类别」，又没真正拦新告警） |
| **2. 首方 `-Wextra` + `-Werror`** | 根 `CMakeLists.txt:12-14` 加 `-Wextra`（与 `-Werror` 同处）；**先清 §3.4 的 11 条**（6 个生产文件 + `TestSdkSuite.cpp`） | 11 条（7 文件） | 最强：`-Wall + -Wextra` 首方零容忍；第三方不受影响；缓存不失效 | 改 1 个根 CMake + 7 个源文件；需重跑本机+双端 CI（GCC13 可能暴露 Qt/app 新告警，实测证据只到 SDK 83 TU）；触碰 `TestSdkSuite.cpp:947` 要守 #568 计数（9/8/144/143）与 #567 D-2「触碰即补」；**显式推翻 #565 D4「不新增警告类别」**；需纯新增注记 §7.4（及可选 AGENTS） | 若团队决定「警告面扩展」值得做，这一档才有意义；改动面小、存量 11 条、代价主要是政策裁决与新 CI 观察 |
| **3. 分阶段** | 阶段 1：只清 11 条存量（不改任何编译选项；可先合并，0 行为变更）；阶段 2：另 PR 在根 `CMakeLists.txt:12-14` 加 `-Wextra`（此时 `-Werror` 已保证清完，CI 直接绿） | 阶段 1 清 11 条；阶段 2 存量 0 | 同档 2（最终） | 两个小 PR，每步可独立验证/回退；阶段 1 不触发 D4 政策争议（不是新警告类别，只修既有代码的潜在告警）；阶段 2 仍需 D4 新裁决 | **推荐给想落 `-Wextra` 的路径**；比一步走风险低 |

> 注意：`sdk/test/TestSdkSuite.cpp:947` 的 `-Wtype-limits` 是 unsigned `>= 0` 恒真；修复时若改成常量/删比较，必须
> 保持断言意图与行为等价（属测试判据写法，牵涉 #567 A-T1/§6 纪律）；最稳妥是在实施票中列为单独一项并补一次变异验证。

---

## 4. 改动面清单与联动

### 4.1 各方案触及的文件 / 位置

| 方案 | 需要改的文件（仅列落地面，非本票执行） | 纯新增注记落点 | 仓库设置（非文件） |
|---|---|---|---|
| **分支保护：required `invariants`（可靠版）** | `.github/workflows/invariants.yml`：删/改 `pull_request.paths`（`:24-35`；可保留 push paths `:13-23`）。`push` 触发与 job 不变即无需改其它 | `doc/test-integrity-spec.md` §7.4 `:310-316` 后追加 #565 后续注记（说明 required 目标与 workflow 触发形态）；`AGENTS.md:105` NOTES CI 段/命令区可选一行 | 用 branch protection 或 ruleset 把 `invariants` 设为 required（当前无保护，需 `PUT .../protection` 或 `POST .../rulesets`；管理员权限已具备） |
| **分支保护：required `coverage`/`windows`（需重构）** | `sdk-coverage.yml` `:31-49`、`sdk-windows.yml` `:41-59`：`pull_request` 去 paths，改为「总触发 + changed-files 检测作业 + 重活 job `if:` / 聚合 `if: always()` 门」；可能新增 job 名（required 检查名随之变化，必须同步设置）；`release-windows.yml` 不需动 | 同上 §7.4 注记 + `AGENTS.md` CI 段 | required checks 名单（`coverage`/`windows` 或新门名） |
| **ruleset required workflows** | 无仓库文件改动（但个人账号不可用；若迁到组织需另议） | §7.4 注记（若记录裁决） | 不适用本仓 |
| **审计扩项 A/B（`--ctest` 属性）** | `scripts/audit_invariants.py`：新增函数（如 `audit_ctest_properties()`，`--ctest` 分支调用；头部约束注释可补「只读 JSON」），`main()` `:597-598` 处接入；不改 workflow（`scripts/**` 已在三处 paths 内；`--ctest` 自动在两条主 workflow 执行） | `doc/test-integrity-spec.md` §7.4 `:316` 后纯新增「审计项 12 → 13」注记；§8.3 `:361` 后（或 #567/#568 注记旁）新增一行；`AGENTS.md` 命令区 `:88-93` 注释可选更新 | 无 |
| **审计扩项 C（ENV-7 静态）** | 同上（默认模式也会跑，所以还会在 `invariants.yml` 执行）；若只想要 `--ctest` 模式可放 `audit_ctest` 内 | 同 A/B | 无 |
| **警告面档 1/2/3** | 根 `CMakeLists.txt:12-14`（仅档 1/2/3 阶段 2）；清理 11 条：`sdk/MusicPlayer.cpp:478`、`sdk/audio/device/AudioDevice.cpp:88,94`、`sdk/audio/resample/AudioResample.cpp:100`、`sdk/audio/decode/AudioDecode.cpp:90`、`sdk/extractor/asf/ASFExtractor.cpp:676,901`、`sdk/extractor/mp3/ID3.cpp:890`、`sdk/test/TestSdkSuite.cpp:947`。**不改** `cmake/toolchain/*`、`cmake/utils.cmake` | `doc/test-integrity-spec.md` §7.4 后新注记（写明警告面政策变更/存量清单/是否新增类别）；`AGENTS.md` 若有 CI/构建说明段可加一句（`AGENTS.md:105` 附近）；`doc/error-and-instrumentation-spec.md` 仅当涉及「审计/观测边界」才需要，不涉及 | 无 |

### 4.2 与既有裁决/硬不变量的联动

| 既有约束 | 本票方案是否踩 / 如何处理 |
|---|---|
| **#565 D4**（`-Werror` 策略） | 现 master 已落地其 D4：根 `CMakeLists.txt:12-14` 首方 `-Werror`；**不改 toolchain/utils/ARM** 仍须遵守。档 0 完全符合。档 2/3 若加 `-Wextra` 到根 CMake：不改 toolchain/utils/缓存 key 与之相容，但 **「不新增警告类别（不引入 `-Wextra` 等）」被直接推翻** → 必须新开票/新裁决并在 `doc/test-integrity-spec.md` §7.4 纯新增注记 + `AGENTS.md` 说明，不能默认做。档 1 同理且更弱。D7「`scripts/audit_invariants.py` 本身不改、不新增审计项」是 #565 的落地票范围（#569），不构成对后续新票的永久禁令；但新增审计项必须在规格里记账（12→13）。 |
| **#568**（TestSdkSuite 双轨） | 维持双轨、不迁移不删；`ctest` 15 目标不变；**doctest/legacy 计数（702/32/3292、9/8/144/143）不作门禁、不设审计项** → 候选 E 排除；候选 A 只读 ctest 配置属性不涉及用例计数，不违反。档 2/3 若要改 `TestSdkSuite.cpp:947`，需守住 9 个 `test_*` 定义 / 8 group / 144 `check(`/143 调用点（改判据写法不得改变定义数/计数），且按 #567 D-2「触碰即补」补一次变异取证；若不想碰 legacy 测试，可只在测试侧用等价写法消除告警（如参数化或改类型）但不能放宽断言。 |
| **#566 D1-D2**（覆盖率门禁） | 33% 维持、不调高不调低、不加反回退；两处真源不修改；`audit_coverage_gate()` 不动。本票所有候选（审计扩项/警告面/分支保护）均不改覆盖率数值或语义。若将来修改根 CMake `-Wextra/-Werror` 或清 warning 代码，运行期行为不变 → 覆盖率预期不变；覆盖度仅在实测层面重跑确认，不构成门槛变更。 |
| **硬不变量**（判据 115 / 锚点 39 / 命令口 22 / ABI 2 / AppUiPorts 4 / ctest 15 / BadInput 55 例 400 断言） | 本轮本机 `audit_invariants.py --ctest` 实测：115=102/10/3、锚点 39、命令口 22、ABI 2、AppUiPorts 4、ctest 15；BadInput 55/400 不在脚本输出但属外部基线。上述方案均不增删 ctest 目标、不改测试判据/名称/错误码/端口/格式清单 → 全部守恒。审计项若新增只改变脚本函数数与 §7.4 审计项记账（12→13），不改变这 7 个硬不变量。 |
| **§4.6 / §7.3（审计不进 ctest、覆盖率 33%）** | 新审计项仍只挂在 `audit_invariants.py`、不是 ctest 目标；ctest 目标数仍 15。`invariants.yml` 仍不跑 `--ctest`。 |
| **#567 注记** | ENV-7 29 处与 `// env-dep:` 0 命中已由 #567 明示「不做回填、新写法自注记起遵守」；候选 C 若把它变成门禁，应先确认不改写其「现状时点注记」性质；候选 D 当前不可做。legacy TIMEOUT 60 是 #567 落地值，候选 A 守卫它不改值。 |

---

## 5. 事实 / 推断分界与未验证项

**已实测（API / CI 日志 / 命令 / 文件行号）**

- 仓库 public、owner User、master 无保护、rulesets `[]`、`rules/branches/master` `[]`、check-runs 名称与成功状态；
  doc-only PR head `2e093e0744...` 只有 `invariants` 一个 check；doc-only 合并 `5e5b881a1` 同样只有 `invariants`。
- 三条 workflow 的 `name/job/paths/步骤位置`；`invariants` 整 run 约 21–22 s；Linux run `49816608988` 审计步 0.68 s；
  Linux 项目构建 0 warning、3rdparty 228 条编译器 warning（+1 条 FFmpeg configure 文本 = `warning:` 229 行）；
  Windows run `49816609022` 0 条编译器 warning；本机 `audit_invariants.py --ctest` exit 0（全部 `[ok]`）。
- 全新临时 configure（无任何编译产物）下 `CTestTestfile.cmake` 已生成可读、`ctest --show-only=json-v1` exit 0 且
  15 个目标属性/命令与 §2.4 表一致；`cfgprobe` 中无 `.exe`。
- MinGW 7.3.0 97/97 TU 的 `-Wextra` 探针：基线 0、加 `-Wextra` 11 条/7 文件（§3.4 表）；WSL g++13.3.0 83 个 SDK TU
  同组 11 条、0 额外类别（手工 include，非 CMake 构建）。
- tracked 代码 `// env-dep:` 0 命中；ENV-4 位于 `test_bad_input.cpp:995`；`test_player_integration.cpp` 29 处设备守卫
  行号与 27+2 分布；`sdk/test/CMakeLists.txt` / `app/CMakeLists.txt` 中 TIMEOUT 与 `SB_MEDIA_DIR` 的行号。
- 官方文档引用（§1 各 URL）：path 过滤跳过 → checks Pending 阻塞；job 被 `if:` 跳过 → Success；`workflow_dispatch`
  checks 不满足 required；check 名 = job name；rulesets/required workflows 的 plan 与层级限制；merge queue 组织限制。

**推断 / 未在 CI 实跑验证的项**

- **Linux CI 上 `ctest --show-only=json-v1` 的具体 ctest 版本**：本机 Windows 3.31.6 已验证；Linux runner 上 ctest
  已能跑 `run_linux.sh:29` 的 `ctest -R sdk_`，版本未从日志确认（`--show-only=json-v1` 需 CMake ≥3.17，Ubuntu 24.04
  预装满足，但属推断）。
- **Linux app 9 个源 TU 的 `-Wextra` 告警**：本地 WSL 无 Qt5 头未测；MinGW 下为 0；推断 Linux app 也基本为 0，
  但若加 `-Wextra` 必须由 `sdk-coverage` CI 实跑确认（Qt 生成代码/宏展开可能有 GCC13 特有告警）。
- **WSL GCC13 探针的保真度**：是手工 include/flags 的 `-fsyntax-only`，不是 CMake Linux 构建；ffmpeg/ogg 配置头
  来自源码/Windows dist 暂存（仅用于通过头依赖），未模拟 `-DENABLE_COVERAGE` 宏等；因此其「0 条额外告警」不能完全
  替代真实 Linux CI 的 `-Wextra` 跑。MinGW 97 TU 的 `-Wextra` 结果是完整、同一 toolchain 的实测。
- **ruleset API 在个人仓库上 `workflows` 规则的可用性**：文档说 org/enterprise 级、本仓 owner 为 User，判断
  不可用；REST repo rulesets schema 列了 `workflows`；未实际创建验证（本票禁止改仓库设置）。
- **ruleset `evaluate` 在 Free 计划上的行为**：文档说 `evaluate` 的 insights 仅 Enterprise；无 Enterprise 时不打算使用。
- **required check 对 fork PR / 其他事件边界**：未在本仓实测 fork PR；按官方文档 `pull_request` 事件可用。
- **修改后 CI 时长/告警**：分支保护重构与 `-Wextra` 落地后的实际 CI 时长、Linux app 告警数、以及是否还有其他
  未在本地复现的告警，均需在实施票的分支上实跑确认。

---

## 6. 证据索引（可复跑）

- **GitHub API 只读**：
  - `gh api repos/wt159/SoundBridge`；`gh api users/wt159`；`gh api repos/wt159/SoundBridge/branches/master`；
    `gh api repos/wt159/SoundBridge/branches/master/protection`（404）；`gh api repos/wt159/SoundBridge/rulesets`（`[]`）；
    `gh api repos/wt159/SoundBridge/rules/branches/master`（`[]`）。
  - `gh api repos/wt159/SoundBridge/commits/6f23f38b4/check-runs`（coverage/windows/invariants）；
    `gh api repos/wt159/SoundBridge/commits/5e5b881a1/check-runs`（仅 invariants）；
    `gh run list --commit 2e093e0744bebd1f10e02fd2cb98fe15337cb19a`（仅 invariants，run `49846607172`）。
  - `gh run view 49816608988 --log`（Linux coverage）；`gh run view 49816609022 --log`（Windows）；`gh run view 49846785578 --json jobs`。
- **仓库文件（当前 master）**：
  - `.github/workflows/invariants.yml:1,10-36,42-45,51-52`
  - `.github/workflows/sdk-coverage.yml:1,7-50,57-60,72-76,88-98`；`.github/workflows/sdk-windows.yml:1,17-59,67-78,96,131-139,151-170,181,223`
  - `CMakeLists.txt:8-14`；`cmake/utils.cmake:35-49`；`cmake/toolchain/toolchain.linux_x86_64_gcc.cmake:17-18`；
    `cmake/toolchain/toolchain.windows_x86_64_mingw.cmake:30-31`；`cmake/toolchain/toolchain.linux_arm_gnueabihf_gcc.cmake:13-21`
  - `scripts/audit_invariants.py:9-13,22-27,29-39,41-55,92-162,166-256,260-288,293-305,371-578,580-615`
  - `sdk/test/CMakeLists.txt:75-79,80-146,222-224,236-286,327`；`app/CMakeLists.txt:117-129`
  - `doc/test-integrity-spec.md:133-157,304,310-316,361-383,437`
  - `AGENTS.md:88-93,105`
  - `scripts/setup_windows_env.ps1:173-188,211-218`
- **本机/CI 取证命令**：
  - `python scripts/audit_invariants.py --ctest`（本机 exit 0；`--ctest` 输出 `[ok] ctest 目标: 15`）
  - 临时 configure：`cmake -S . -B .workbuddy/tmp/wayfinder-chart-20261217/mapA/cfgprobe -DCMAKE_BUILD_TYPE=Debug -DCMAKE_TOOLCHAIN_FILE=.../toolchain.windows_x86_64_mingw.cmake -G "MinGW Makefiles"`
  - `ctest --test-dir .workbuddy/tmp/wayfinder-chart-20261217/mapA/cfgprobe --show-only=json-v1`（15 tests）
  - MinGW `-Wextra` 探针脚本：`.workbuddy/tmp/wayfinder-chart-20261217/mapA/probe_wextra.py`（输出 `wextra_probe.json` / `wextra_probe.txt`）
  - WSL 探针：`.workbuddy/tmp/wayfinder-chart-20261217/mapA/wsl_probe.sh` / `wsl_retry*.sh`（输出 `wsl_probe.txt`；临时头暂存在 WSL `/tmp/sbinc`，不在仓库）
  - `git grep -n "// env-dep:" -- sdk app .github scripts`（0）；`grep -n "(ENV-4)" sdk/test/unit/test_bad_input.cpp`（:995）
- **官方文档**：
  - https://docs.github.com/en/repositories/configuring-branches-and-merges-in-your-repository/managing-protected-branches/about-protected-branches
  - https://docs.github.com/en/repositories/configuring-branches-and-merges-in-your-repository/managing-rulesets/about-rulesets
  - https://docs.github.com/en/repositories/configuring-branches-and-merges-in-your-repository/managing-rulesets/available-rules-for-rulesets
  - https://docs.github.com/en/repositories/configuring-branches-and-merges-in-your-repository/managing-rulesets/troubleshooting-rules
  - https://docs.github.com/en/actions/how-tos/write-workflows/choose-when-workflows-run/trigger-a-workflow
  - https://docs.github.com/en/pull-requests/how-tos/merge-and-close-pull-requests/troubleshooting-required-status-checks
  - https://docs.github.com/en/repositories/configuring-branches-and-merges-in-your-repository/configuring-pull-request-merges/managing-a-merge-queue
  - https://docs.github.com/en/rest/branches/branch-protection
  - https://docs.github.com/en/rest/repos/rules
