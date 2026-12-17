#pragma once

#include <pcre2.h>

#include <string>
#include <vector>

namespace xxmi {

std::vector<pcre2_code*> globbing_vector_to_regex(const std::vector<std::wstring> &patterns,
		void (*log_info)(const std::wstring &));
void free_globbing_vector(std::vector<pcre2_code*> &patterns);

// One match data per pattern, made once per directory rather than per entry.
class ExcludeMatchData {
public:
	bool Matches(const std::string &filename, const std::vector<pcre2_code*> &patterns) const;

	explicit ExcludeMatchData(const std::vector<pcre2_code*> &patterns)
	{
		for (pcre2_code *regex : patterns)
			data.push_back(pcre2_match_data_create_from_pattern(regex, nullptr));
	}

	~ExcludeMatchData()
	{
		for (pcre2_match_data *md : data)
			pcre2_match_data_free(md);
	}

	ExcludeMatchData(const ExcludeMatchData &) = delete;
	ExcludeMatchData &operator=(const ExcludeMatchData &) = delete;

private:
	std::vector<pcre2_match_data*> data;
};

}
