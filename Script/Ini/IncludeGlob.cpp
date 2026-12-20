#include "Script/Ini/IncludeGlob.h"
#include "Core/Text.h"

namespace xxmi {

using std::string;
using std::vector;
using std::wstring;

static pcre2_code* glob_to_regex(const wstring &pattern, void (*log_info)(const wstring &))
{
	PCRE2_UCHAR *converted = nullptr;
	PCRE2_SIZE blength = 0;
	pcre2_code *regex = nullptr;
	string apattern = narrow_low_bytes(pattern);
	PCRE2_SIZE err_off;
	int err;

	if (pcre2_pattern_convert(reinterpret_cast<PCRE2_SPTR>(apattern.c_str()),
				apattern.length(), PCRE2_CONVERT_GLOB,
				&converted, &blength, nullptr)) {
		log_info(L"Bad pattern: exclude_recursive=" + pattern + L"\n");
		return nullptr;
	}

	regex = pcre2_compile(converted, blength, PCRE2_CASELESS, &err, &err_off, nullptr);
	if (!regex)
		log_info(L"WARNING: exclude_recursive PCRE2 regex compilation failed");

	pcre2_converted_pattern_free(converted);
	return regex;
}

vector<pcre2_code*> globbing_vector_to_regex(const vector<wstring> &globbing_patterns, void (*log_info)(const wstring &))
{
	vector<pcre2_code*> ret;
	pcre2_code *regex;

	for (wstring pattern : globbing_patterns) {
		regex = glob_to_regex(pattern, log_info);
		if (regex)
			ret.push_back(regex);
	}

	return ret;
}

void free_globbing_vector(const vector<pcre2_code*> &patterns)
{
	for (pcre2_code *regex : patterns)
		pcre2_code_free(regex);
}

bool matches_globbing_vector(const string &filename, const vector<pcre2_code*> &patterns)
{
	pcre2_match_data *md;
	int rc;

	for (pcre2_code *regex : patterns) {
		md = pcre2_match_data_create_from_pattern(regex, nullptr);
		rc = pcre2_match(regex, (PCRE2_SPTR)filename.c_str(), PCRE2_ZERO_TERMINATED, 0, 0, md, nullptr);
		pcre2_match_data_free(md);
		if (rc > 0)
			return true;
	}

	return false;
}

}
