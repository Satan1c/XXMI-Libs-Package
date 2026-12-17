#pragma once

#include "CommandList.h"

void UpdateCursorInfo(CommandListState *state);
void UpdateCursorInfoEx(CommandListState *state);
void UpdateCursorResources(CommandListState *state);
float HeuristicGetWindowWidth(CommandListState *state);
float HeuristicGetWindowHeight(CommandListState *state);
