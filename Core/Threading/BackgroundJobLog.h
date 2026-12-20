#pragma once

// Routes the exceptions that escape background jobs to the log.
// Call before the first Post to the shared worker; later calls do nothing.
void install_background_job_error_logger();
