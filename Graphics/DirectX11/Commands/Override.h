#pragma once

#include <DirectXMath.h>
#include <d3d11_1.h>
#include <vector>

#include "../util.h"
#include "../../../Core/Overrides/KeyOverride.h"
#include "../../../Core/Overrides/OverrideGlobalSave.h"
#include "../../../Core/Overrides/OverrideTransition.h"
#include "../../../Core/Overrides/PresetOverride.h"
#include "../../../Graphics/DirectX11/Input/input.h"
#include "../D3D11Device.h"

// The override logic lives in Core/Overrides; only the ini parsing stays here.
using xxmi::CurrentTransition;
using xxmi::KeyOverride;
using xxmi::KeyOverrideCycle;
using xxmi::KeyOverrideCycleBack;
using xxmi::KeyOverrideType;
using xxmi::KeyOverrideTypeNames;
using xxmi::Override;
using xxmi::OverrideGlobalSave;
using xxmi::OverrideParam;
using xxmi::OverrideParams;
using xxmi::OverrideSave;
using xxmi::OverrideTransition;
using xxmi::OverrideVars;
using xxmi::PresetOverride;
using xxmi::PresetOverrideMap;
using xxmi::presetOverrides;
using xxmi::TransitionType;
using xxmi::TransitionTypeNames;

void ParseOverrideSection(Override &preset, LPCWSTR section);
void ParseKeyOverrideCycleSection(KeyOverrideCycle &cycle, LPCWSTR section);
