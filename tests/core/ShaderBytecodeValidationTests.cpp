#include "../../Core/ShaderBytecodeValidation.h"

#include <cassert>
#include <cstring>
#include <vector>

using namespace xxmi::core;

static void put_u32(std::vector<uint8_t> &out, const size_t at, const uint32_t value)
{
	std::memcpy(out.data() + at, &value, sizeof(value));
}

// One SHEX chunk holding just a version token and its length in words:
static std::vector<uint8_t> build_dxbc(const uint32_t version_token)
{
	constexpr uint32_t chunk_offset = 32 + 4;
	constexpr uint32_t chunk_length = 8;
	std::vector<uint8_t> out(chunk_offset + 8 + chunk_length, 0);

	std::memcpy(out.data(), "DXBC", 4);
	put_u32(out, 24, static_cast<uint32_t>(out.size()));
	put_u32(out, 28, 1);
	put_u32(out, 32, chunk_offset);
	std::memcpy(out.data() + chunk_offset, "SHEX", 4);
	put_u32(out, chunk_offset + 4, chunk_length);
	put_u32(out, chunk_offset + 8, version_token);
	put_u32(out, chunk_offset + 12, chunk_length / 4);
	return out;
}

static void test_valid_bytecode()
{
	// The program type is the high half of the token: 0 is a pixel shader, 1 a vertex shader:
	const std::vector<uint8_t> ps = build_dxbc(0x00000050);
	const std::vector<uint8_t> vs = build_dxbc(0x00010050);

	uint32_t version = 0;
	assert(shader_bytecode_dxbc_version(ps.data(), ps.size(), &version));
	assert(version == 0x00000050);

	assert(shader_bytecode_matches_stage(ps.data(), ps.size(), ShaderStage::PS));
	assert(!shader_bytecode_matches_stage(ps.data(), ps.size(), ShaderStage::VS));
	assert(shader_bytecode_matches_stage(vs.data(), vs.size(), ShaderStage::VS));
}

static void test_rejects_malformed()
{
	uint32_t version;
	const std::vector<uint8_t> good = build_dxbc(0x00000050);

	assert(!shader_bytecode_dxbc_version(nullptr, 0, &version));
	assert(!shader_bytecode_dxbc_version(good.data(), 16, &version));

	std::vector<uint8_t> bad = good;
	bad[0] = 'X';
	assert(!shader_bytecode_dxbc_version(bad.data(), bad.size(), &version));

	// The declared total size must match the buffer:
	bad = good;
	put_u32(bad, 24, static_cast<uint32_t>(bad.size()) + 4);
	assert(!shader_bytecode_dxbc_version(bad.data(), bad.size(), &version));

	// A chunk offset pointing back into the header:
	bad = good;
	put_u32(bad, 32, 8);
	assert(!shader_bytecode_dxbc_version(bad.data(), bad.size(), &version));

	// A chunk length running past the end:
	bad = good;
	put_u32(bad, 36 + 4, 0x7fffffff);
	assert(!shader_bytecode_dxbc_version(bad.data(), bad.size(), &version));

	// The code chunk's word count must agree with its length:
	bad = good;
	put_u32(bad, 36 + 12, 99);
	assert(!shader_bytecode_dxbc_version(bad.data(), bad.size(), &version));

	// Program types above compute are not D3D11:
	const std::vector<uint8_t> future = build_dxbc(0x00060050);
	assert(!shader_bytecode_dxbc_version(future.data(), future.size(), &version));

	// No code chunk at all:
	bad = good;
	std::memcpy(bad.data() + 36, "ABCD", 4);
	assert(!shader_bytecode_dxbc_version(bad.data(), bad.size(), &version));
}

int main()
{
	test_valid_bytecode();
	test_rejects_malformed();
	return 0;
}
