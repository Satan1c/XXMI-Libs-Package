#pragma once

#include <pcre2.h>

#include <string>
#include <vector>

namespace xxmi {

std::vector<pcre2_code*> globbing_vector_to_regex(const std::vector<std::wstring> &patterns,
		void (*log_info)(const std::wstring &));
void free_globbing_vector(const std::vector<pcre2_code*> &patterns);

bool matches_globbing_vector(const std::string &filename, const std::vector<pcre2_code*> &patterns);

}
