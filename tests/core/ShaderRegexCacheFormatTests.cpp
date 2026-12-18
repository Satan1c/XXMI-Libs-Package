#include "../../Core/ShaderRegexCacheFormat.h"

#include <cassert>
#include <cstddef>
#include <cstring>
#include <vector>

using namespace xxmi::core;

static std::vector<uint8_t> build(const uint32_t generation)
{
	ShaderRegexCacheIndex index;
	index.reset(generation);

	// Inserted out of order on purpose: the index must sort them.
	ShaderRegexCacheRecord *r = index.find_or_insert(ShaderStage::PS, 0x20);
	r->match_pool_index = 0;
	r->match_count = 2;
	index.match_pool = { 3, 7 };

	r = index.find_or_insert(ShaderStage::VS, 0x90);
	r->blob_offset = 4096;
	r->blob_size = 100;
	r->match_pool_index = 1;
	r->match_count = 1;
	r->patched = 1;
	index.header.blob_size = 8192;

	index.find_or_insert(ShaderStage::PS, 0x10);
	return index.serialize();
}

static void test_stage_table()
{
	assert(shader_stage_from_label(L"PS") == ShaderStage::PS);
	assert(shader_stage_from_label(L"cs") == ShaderStage::CS);
	assert(shader_stage_from_label(L"psx") == ShaderStage::INVALID);
	assert(shader_stage_from_label(nullptr) == ShaderStage::INVALID);
	assert(shader_stage_from_letter(L'g') == ShaderStage::GS);
	assert(shader_stage_from_dxbc_type(3) == ShaderStage::HS);
	assert(!std::strcmp(shader_stage_info_at(ShaderStage::INVALID).model_prefix, "xx"));
}

static void test_roundtrip_and_find()
{
	const std::vector<uint8_t> bytes = build(0x1234);

	ShaderRegexCacheIndex index;
	assert(index.parse(bytes.data(), bytes.size()));
	assert(index.records.size() == 3);
	assert(index.header.record_count == 3);
	assert(index.match_pool.size() == 2);
	assert(shader_regex_cache_generation_matches(index.header, 0x1234));
	assert(!shader_regex_cache_generation_matches(index.header, 0x1235));

	// Sorted by (stage, hash): VS < PS in enum order, then hash ascending:
	assert(index.records[0].shader_type == ShaderStage::VS);
	assert(index.records[1].hash == 0x10);
	assert(index.records[2].hash == 0x20);

	ShaderRegexCacheRecord *const r = index.find(ShaderStage::PS, 0x20);
	assert(r && r->match_count == 2 && index.match_pool[r->match_pool_index + 1] == 7);
	assert(!index.find(ShaderStage::PS, 0x21));
	assert(!index.find(ShaderStage::CS, 0x20));
	assert(index.find_or_insert(ShaderStage::PS, 0x20) == r);
}

static void test_rejects_bad_files()
{
	const std::vector<uint8_t> good = build(1);
	ShaderRegexCacheIndex index;

	assert(!index.parse(good.data(), 10));

	std::vector<uint8_t> trailing = good;
	trailing.push_back(0);
	assert(!index.parse(trailing.data(), trailing.size()));
	assert(!index.parse(good.data(), good.size() - 1));

	std::vector<uint8_t> bad_magic = good;
	bad_magic[0] ^= 0xff;
	assert(!index.parse(bad_magic.data(), bad_magic.size()));

	std::vector<uint8_t> bad_version = good;
	bad_version[4] ^= 0xff;
	assert(!index.parse(bad_version.data(), bad_version.size()));

	// Caches written before the version bump to 3 must be discarded:
	std::vector<uint8_t> version_2 = good;
	const uint32_t old_version = 2;
	std::memcpy(version_2.data() + offsetof(ShaderRegexCacheHeader, version), &old_version, sizeof(old_version));
	assert(!index.parse(version_2.data(), version_2.size()));

	// A failed parse must not clobber the existing contents:
	assert(index.records.empty());
}

static std::vector<uint8_t> with_record(void (*mutate)(ShaderRegexCacheRecord &))
{
	std::vector<uint8_t> bytes = build(1);
	ShaderRegexCacheRecord r{};
	std::memcpy(&r, bytes.data() + sizeof(ShaderRegexCacheHeader), sizeof(r));
	mutate(r);
	std::memcpy(bytes.data() + sizeof(ShaderRegexCacheHeader), &r, sizeof(r));
	return bytes;
}

static void test_rejects_bad_records()
{
	ShaderRegexCacheIndex index;
	std::vector<uint8_t> b;

	b = with_record([](ShaderRegexCacheRecord &r) { r.shader_type = ShaderStage::COUNT; });
	assert(!index.parse(b.data(), b.size()));

	b = with_record([](ShaderRegexCacheRecord &r) { r.blob_offset = ~0ull - 10; });
	assert(!index.parse(b.data(), b.size()));

	b = with_record([](ShaderRegexCacheRecord &r) { r.blob_size = 9000; });
	assert(!index.parse(b.data(), b.size()));

	b = with_record([](ShaderRegexCacheRecord &r) { r.match_count = 5; r.match_pool_index = 0xfffffffe; });
	assert(!index.parse(b.data(), b.size()));

	// Breaking the sort order (the VS record now sorts after the PS ones):
	b = with_record([](ShaderRegexCacheRecord &r) { r.shader_type = ShaderStage::CS; });
	assert(!index.parse(b.data(), b.size()));

	// Blocks are always aligned, so a range that is merely in bounds is still corrupt:
	b = with_record([](ShaderRegexCacheRecord &r) { r.blob_offset = 4097; });
	assert(!index.parse(b.data(), b.size()));

	b = with_record([](ShaderRegexCacheRecord &r) { r.patched = 2; });
	assert(!index.parse(b.data(), b.size()));

	// A patched record with no matches could never have been produced by the analysis:
	b = with_record([](ShaderRegexCacheRecord &r) { r.match_count = 0; });
	assert(!index.parse(b.data(), b.size()));

	// An unpatched record may leave blob_size at 0 (a failed append), wherever its offset points:
	b = with_record([](ShaderRegexCacheRecord &r) { r.patched = 0; r.blob_size = 0; r.blob_offset = 5; });
	assert(index.parse(b.data(), b.size()));
}

int main()
{
	test_stage_table();
	test_roundtrip_and_find();
	test_rejects_bad_files();
	test_rejects_bad_records();
	return 0;
}
