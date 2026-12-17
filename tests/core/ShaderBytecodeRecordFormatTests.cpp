#include "../../Core/ShaderBytecodeRecordFormat.h"

#include <cassert>
#include <cstring>
#include <vector>

using namespace xxmi::core;

static std::vector<uint8_t> build()
{
	ShaderBytecodeRecordIndex index;
	index.reset();
	assert(index.header.next_epoch == 1);

	// Inserted out of order on purpose: the index must sort them.
	ShaderBytecodeRecordEntry *e = index.find_or_insert(ShaderStage::PS, 0x20);
	e->blob_offset = 0;
	e->blob_size = 100;
	e->last_seen = 5;

	e = index.find_or_insert(ShaderStage::VS, 0x90);
	e->blob_offset = 4096;
	e->blob_size = 200;
	e->last_seen = 7;

	index.find_or_insert(ShaderStage::PS, 0x10);
	index.header.blob_size = 8192;
	return index.serialize();
}

static void test_roundtrip_and_find()
{
	const std::vector<uint8_t> bytes = build();

	ShaderBytecodeRecordIndex index;
	assert(index.parse(bytes.data(), bytes.size()));
	assert(index.records.size() == 3);
	assert(index.header.record_count == 3);

	// Sorted by (stage, hash): VS < PS in enum order, then hash ascending:
	assert(index.records[0].stage == ShaderStage::VS);
	assert(index.records[1].hash == 0x10);
	assert(index.records[2].hash == 0x20);

	ShaderBytecodeRecordEntry *const e = index.find(ShaderStage::PS, 0x20);
	assert(e && e->blob_size == 100);
	assert(!index.find(ShaderStage::PS, 0x21));
	assert(index.find_or_insert(ShaderStage::PS, 0x20) == e);
}

static void test_rejects_bad_files()
{
	const std::vector<uint8_t> good = build();
	ShaderBytecodeRecordIndex index;

	assert(!index.parse(good.data(), 10));
	assert(!index.parse(good.data(), good.size() - 1));

	std::vector<uint8_t> trailing = good;
	trailing.push_back(0);
	assert(!index.parse(trailing.data(), trailing.size()));

	std::vector<uint8_t> bad_magic = good;
	bad_magic[0] ^= 0xff;
	assert(!index.parse(bad_magic.data(), bad_magic.size()));

	// A failed parse must not clobber the existing contents:
	assert(index.records.empty());
}

static std::vector<uint8_t> with_entry(void (*mutate)(ShaderBytecodeRecordEntry &))
{
	std::vector<uint8_t> bytes = build();
	ShaderBytecodeRecordEntry e{};
	std::memcpy(&e, bytes.data() + sizeof(ShaderBytecodeRecordFileHeader), sizeof(e));
	mutate(e);
	std::memcpy(bytes.data() + sizeof(ShaderBytecodeRecordFileHeader), &e, sizeof(e));
	return bytes;
}

static void test_rejects_bad_records()
{
	ShaderBytecodeRecordIndex index;
	std::vector<uint8_t> b;

	b = with_entry([](ShaderBytecodeRecordEntry &e) { e.stage = ShaderStage::COUNT; });
	assert(!index.parse(b.data(), b.size()));

	b = with_entry([](ShaderBytecodeRecordEntry &e) { e.blob_offset = ~0ull - 10; });
	assert(!index.parse(b.data(), b.size()));

	b = with_entry([](ShaderBytecodeRecordEntry &e) { e.blob_size = 9000; });
	assert(!index.parse(b.data(), b.size()));

	// Breaking the sort order (the VS record now sorts after the PS ones):
	b = with_entry([](ShaderBytecodeRecordEntry &e) { e.stage = ShaderStage::CS; });
	assert(!index.parse(b.data(), b.size()));

	// Blocks are always aligned, so a range that is merely in bounds is still corrupt:
	b = with_entry([](ShaderBytecodeRecordEntry &e) { e.blob_offset = 4097; });
	assert(!index.parse(b.data(), b.size()));

	// A record left with blob_size 0 by a failed append is tolerated, so save() can repair it:
	b = with_entry([](ShaderBytecodeRecordEntry &e) { e.blob_size = 0; e.blob_offset = 5; });
	assert(index.parse(b.data(), b.size()));
}

static void test_parse_recovers_epoch()
{
	std::vector<uint8_t> bytes = build();
	ShaderBytecodeRecordFileHeader h{};
	std::memcpy(&h, bytes.data(), sizeof(h));
	h.next_epoch = 1;
	h.reserved = 0xdeadbeef;
	std::memcpy(bytes.data(), &h, sizeof(h));

	ShaderBytecodeRecordIndex index;
	assert(index.parse(bytes.data(), bytes.size()));

	// The newest record was last seen at epoch 7, so the next save must stamp above it:
	assert(index.header.next_epoch == 7);
	assert(index.header.reserved == 0);
}

static void test_rebase_epochs_before_wrap()
{
	ShaderBytecodeRecordIndex index;
	index.reset();

	index.find_or_insert(ShaderStage::PS, 1)->last_seen = 900;
	index.find_or_insert(ShaderStage::PS, 2)->last_seen = 100;
	index.find_or_insert(ShaderStage::VS, 3)->last_seen = 500;

	index.rebase_epochs_before_wrap();
	assert(index.find(ShaderStage::PS, 1)->last_seen == 900);

	index.header.next_epoch = UINT32_MAX;
	index.rebase_epochs_before_wrap();

	// Recency order survives and the counter has room again:
	assert(index.header.next_epoch == 3);
	assert(index.find(ShaderStage::PS, 2)->last_seen == 1);
	assert(index.find(ShaderStage::VS, 3)->last_seen == 2);
	assert(index.find(ShaderStage::PS, 1)->last_seen == 3);

	for (size_t i = 1; i < index.records.size(); i++)
		assert(shader_bytecode_record_less(index.records[i - 1], index.records[i]));
}

static void test_prune_keeps_recent_and_sorted()
{
	ShaderBytecodeRecordIndex index;
	index.reset();

	for (uint32_t i = 0; i < 10; i++)
		index.find_or_insert(ShaderStage::PS, i)->last_seen = i * 7 % 10 + 1;

	assert(!index.prune_oldest(10));
	assert(index.prune_oldest(4));
	assert(index.records.size() == 4);

	for (size_t i = 1; i < index.records.size(); i++)
		assert(shader_bytecode_record_less(index.records[i - 1], index.records[i]));
	for (const ShaderBytecodeRecordEntry &e : index.records)
		assert(e.last_seen >= 7);

	// The binary search still works after the re-sort:
	for (const ShaderBytecodeRecordEntry &e : index.records)
		assert(index.find(ShaderStage::PS, e.hash));
}

static void test_prune_one_over_cap_drops_the_oldest()
{
	ShaderBytecodeRecordIndex index;
	index.reset();

	for (uint32_t i = 0; i < 5; i++)
		index.find_or_insert(ShaderStage::PS, i)->last_seen = 10 + i;
	index.find(ShaderStage::PS, 2)->last_seen = 1;

	assert(index.prune_oldest(4));
	assert(index.records.size() == 4);
	assert(!index.find(ShaderStage::PS, 2));

	for (size_t i = 1; i < index.records.size(); i++)
		assert(shader_bytecode_record_less(index.records[i - 1], index.records[i]));
}

int main()
{
	test_roundtrip_and_find();
	test_rejects_bad_files();
	test_rejects_bad_records();
	test_parse_recovers_epoch();
	test_rebase_epochs_before_wrap();
	test_prune_keeps_recent_and_sorted();
	test_prune_one_over_cap_drops_the_oldest();
	return 0;
}
