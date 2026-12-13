#include "BackgroundJobLog.h"

#include <cstdint>
#include <cstdio>
#include <string>

#include "../Common/log.h"
#include "../../Core/Threading/BackgroundWorker.h"

void install_background_job_error_logger()
{
	static const bool installed = [] {
		xxmi::core::background_worker().on_job_error = [](const std::string &message) {
			LogWarning("Background job failed: %s\n", message.c_str());
		};
		return true;
	}();

	(void)installed;
}
