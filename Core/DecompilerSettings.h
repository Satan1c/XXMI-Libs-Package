#pragma once

#include <string>
#include <vector>

struct DecompilerSettings
{
	int IniParamsReg;

	bool recompileVs;
	char ZRepair_DepthTextureReg1, ZRepair_DepthTextureReg2;
	std::string ZRepair_DepthTexture1, ZRepair_DepthTexture2;
	std::vector<std::string> ZRepair_Dependencies1, ZRepair_Dependencies2;
	std::string ZRepair_ZPosCalc1, ZRepair_ZPosCalc2;
	std::string ZRepair_PositionTexture;
	bool ZRepair_DepthBuffer;
	std::string ZRepair_WorldPosCalc;
	std::string BackProject_Vector1, BackProject_Vector2;

	DecompilerSettings() :
		IniParamsReg(-1),
		recompileVs(false),
		ZRepair_DepthTextureReg1('\0'),
		ZRepair_DepthTextureReg2('\0'),
		ZRepair_DepthBuffer(false)
	{}
};
