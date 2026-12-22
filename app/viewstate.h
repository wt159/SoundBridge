#pragma once

// 视图状态派生（ADR 0016 / 规格 §3.1）：`title` / `formattedDuration` /
// `formattedPosition` 的唯一派生点，只读 `playlist` / `currentTrackIndex` /
// `durationMs` / `positionMs` 等原始事实。生产 `PlayerController::publishViewState()`
// 与测试注入替身（`AppUiTests` 的 `inject()`）共用同一函数，测试不再手填派生串。

#include "playerport.h"

void deriveViewState(PlayerViewState &state);
