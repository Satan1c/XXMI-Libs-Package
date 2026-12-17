#include "Core/Threading/BackgroundJobLog.h"

#include <string>

#include "Core/Logging/log.h"
#include "Core/Threading/BackgroundWorker.h"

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
