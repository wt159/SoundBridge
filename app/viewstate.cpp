#include "viewstate.h"

#include "listrow.h"

void deriveViewState(PlayerViewState &state)
{
    state.formattedDuration = listrow::formatTime(state.durationMs);
    state.formattedPosition = listrow::formatTime(state.positionMs);
    if (state.currentTrackIndex >= 0 && state.currentTrackIndex < state.playlist.size()) {
        state.title = state.playlist.at(state.currentTrackIndex);
    } else {
        state.title = "—";
    }
}
