#pragma once

#include <string>

#include "../../Core/State/FrameAnalysisState.h"
#include "ResourceTargetParse.h"

namespace xxmi {

// "analyse_options = dump_rt jps": changes the options of the frame analysis in progress.
struct FrameAnalysisOptionsSpec {
	FrameAnalysisOptions options = FrameAnalysisOptions::INVALID;
};

// "dump = dump_rt ps-t0": dumps one resource, named in the files after the section and the target as written.
struct FrameAnalysisDumpSpec {
	ParsedResourceTarget target;
	std::wstring target_name;
	FrameAnalysisOptions options = FrameAnalysisOptions::INVALID;
};

}
