#include "Script/Commands/CommandParsers.h"
#include "tests/script/RecordingCommandFactory.h"
#include "tests/script/RecordingParseEnvironment.h"
#include "tests/test_support.h"

#include <string>

using namespace xxmi;

namespace {

const std::wstring ini_namespace = L"mod";

const wchar_t *const section = L"CommandListTest";

constexpr int kConstantBuffer = static_cast<int>(CustomResourceBindFlags::CONSTANT_BUFFER);
constexpr int kShaderResource = static_cast<int>(CustomResourceBindFlags::SHADER_RESOURCE);

bool ParseTarget(RecordingParseEnvironment &env, const std::wstring &text, const bool is_source, ParsedResourceTarget *out)
{
	return ParseResourceTarget(text.c_str(), is_source, &ini_namespace, nullptr, true, false, env, out);
}

bool ParseSource(RecordingParseEnvironment &env, const std::wstring &value, ParsedResourceTarget *src,
		ResourceCopyOptions *options)
{
	return ParseResourceCopySource(section, L"ps-t0", value, &ini_namespace, nullptr, env, src, options);
}

// Parses both sides of "<dst> = <value>" the way the directive does, then builds the operation.
bool ParseLine(RecordingParseEnvironment &env, RecordingCommandFactory &factory, const std::wstring &dst_text,
		const std::wstring &value)
{
	ParsedResourceTarget dst;
	ParsedResourceTarget src;
	ResourceCopyOptions options = ResourceCopyOptions::INVALID;

	if (!ParseTarget(env, dst_text, false, &dst))
		return false;
	if (!ParseResourceCopySource(section, dst_text.c_str(), value, &ini_namespace, nullptr, env, &src, &options))
		return false;

	return ParseResourceCopyOperation(section, &ini_namespace, std::move(dst), std::move(src), options, env, factory) != nullptr;
}

}

// The source is parsed token by token, and the index has to survive that:
static void TestStaticPoolSource()
{
	RecordingParseEnvironment env;
	env.pools[L"poolstatic"];
	env.static_pools.insert(L"poolstatic");
	ParsedResourceTarget src;
	ResourceCopyOptions options = ResourceCopyOptions::INVALID;

	EXPECT_TRUE(ParseSource(env, L"copy poolstatic[2]", &src, &options));
	EXPECT_TRUE(src.custom_resource == &env.static_resource);
	EXPECT_EQ(src.static_pool_index.value(), 2.0f);
}

static void TestSourceWithOptions()
{
	RecordingParseEnvironment env;
	env.resources[L"resourcefoo"];
	ParsedResourceTarget src;
	ResourceCopyOptions options = ResourceCopyOptions::INVALID;

	EXPECT_TRUE(ParseSource(env, L"copy resourcefoo", &src, &options));
	EXPECT_TRUE(options == ResourceCopyOptions::COPY);
	EXPECT_TRUE(src.spec.type == ResourceCopyTargetType::CUSTOM_RESOURCE);
	EXPECT_TRUE(src.custom_resource == &env.resources[L"resourcefoo"]);
	EXPECT_TRUE(env.warnings.empty());
}

static void TestSourceRejected()
{
	RecordingParseEnvironment env;
	ParsedResourceTarget src;
	ResourceCopyOptions options = ResourceCopyOptions::INVALID;

	EXPECT_TRUE(!ParseSource(env, L"copy", &src, &options));
	EXPECT_TRUE(options == ResourceCopyOptions::COPY);

	ParsedResourceTarget unknown;
	ResourceCopyOptions no_options = ResourceCopyOptions::INVALID;
	EXPECT_TRUE(!ParseSource(env, L"resourcemissing", &unknown, &no_options));
	EXPECT_TRUE(env.warnings.empty());
}

static void TestUnknownOptionWarningOrder()
{
	RecordingParseEnvironment env;
	env.resources[L"resourcefoo"];
	ParsedResourceTarget src;
	ResourceCopyOptions options = ResourceCopyOptions::INVALID;

	EXPECT_TRUE(ParseSource(env, L"resourcefoo first second third", &src, &options));
	EXPECT_TRUE(options & ResourceCopyOptions::UNKNOWN);

	EXPECT_EQ(env.warnings.size(), 4u);
	EXPECT_TRUE(env.warnings[0].message == L"WARNING: Unknown option: first\n");
	EXPECT_TRUE(env.warnings[1].message == L"WARNING: Unknown option: second\n");
	EXPECT_TRUE(env.warnings[2].message == L"WARNING: Unknown option: third\n");
	EXPECT_TRUE(env.warnings[3].message
		== L"Resource copy source contains invalid options: \"ps-t0 = resourcefoo first second third\"\n - [CommandListTest] @ [mod]\n");
	EXPECT_TRUE(!env.warnings[0].monospace && !env.warnings[3].monospace);
}

static void TestOneUnknownOptionWarns()
{
	RecordingParseEnvironment env;
	env.resources[L"resourcefoo"];
	ParsedResourceTarget src;
	ResourceCopyOptions options = ResourceCopyOptions::INVALID;

	EXPECT_TRUE(ParseSource(env, L"ref resourcefoo unles_null", &src, &options));
	EXPECT_TRUE(options & ResourceCopyOptions::REFERENCE);
	EXPECT_TRUE(src.custom_resource == &env.resources[L"resourcefoo"]);

	EXPECT_EQ(env.warnings.size(), 2u);
	EXPECT_TRUE(env.warnings[0].message == L"WARNING: Unknown option: unles_null\n");
}

static void TestCopyTypeGuess()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	env.resources[L"resourcefoo"];
	env.resources[L"resourcebar"];

	EXPECT_TRUE(ParseLine(env, factory, L"resourcebar", L"ps-t0"));
	EXPECT_TRUE(ParseLine(env, factory, L"o0", L"ps-t0"));
	EXPECT_TRUE(ParseLine(env, factory, L"ps-t0", L"ps-t1"));
	EXPECT_TRUE(ParseLine(env, factory, L"vs-cb0", L"ib"));
	EXPECT_TRUE(ParseLine(env, factory, L"ps-t0", L"resourcefoo"));
	EXPECT_TRUE(ParseLine(env, factory, L"ps-t0", L"copy ps-t1"));
	EXPECT_EQ(factory.copies.size(), 6u);

	EXPECT_TRUE(factory.copies[0].options == ResourceCopyOptions::COPY);
	EXPECT_TRUE(factory.copies[1].options == ResourceCopyOptions::REFERENCE);
	EXPECT_TRUE(factory.copies[2].options == ResourceCopyOptions::REFERENCE);
	EXPECT_TRUE(factory.copies[3].options == ResourceCopyOptions::COPY);
	EXPECT_TRUE(factory.copies[4].options == ResourceCopyOptions::REFERENCE);
	EXPECT_TRUE(factory.copies[5].options == ResourceCopyOptions::COPY);

	EXPECT_TRUE(factory.copies[0].dst.custom_resource == &env.resources[L"resourcebar"]);
	EXPECT_TRUE(factory.copies[4].src.custom_resource == &env.resources[L"resourcefoo"]);
	EXPECT_TRUE(env.warnings.empty());
}

static void TestReferenceCarriesDestinationFlags()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	FakeResource &foo = env.resources[L"resourcefoo"];

	EXPECT_TRUE(ParseLine(env, factory, L"vs-cb0", L"ref resourcefoo"));
	EXPECT_EQ(foo.requested.size(), 1u);
	EXPECT_EQ(static_cast<int>(foo.requested[0].bind), kConstantBuffer);
	EXPECT_EQ(static_cast<int>(foo.flags.bind), kConstantBuffer);
	EXPECT_EQ(factory.copies.size(), 1u);
	EXPECT_TRUE(env.deferred_flags.empty());

	// A constant buffer cannot also be a shader resource.
	EXPECT_TRUE(!ParseLine(env, factory, L"ps-t0", L"ref resourcefoo"));
	EXPECT_EQ(factory.copies.size(), 1u);
	EXPECT_EQ(env.warnings.size(), 1u);
	EXPECT_TRUE(env.warnings[0].message
		== L"To use resources with incompatible flags explicitly add 'copy' keyword, e.g. 'vs-cb0 = copy ResourceRWBufferCB'\n - [CommandListTest] @ [mod]\n");
	EXPECT_TRUE(!env.warnings[0].monospace);
	EXPECT_EQ(static_cast<int>(foo.flags.bind), kConstantBuffer);
}

static void TestReferenceBetweenResourcesDefersPropagation()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	FakeResource &foo = env.resources[L"resourcefoo"];
	FakeResource &bar = env.resources[L"resourcebar"];
	bar.flags.bind = CustomResourceBindFlags::SHADER_RESOURCE;

	EXPECT_TRUE(ParseLine(env, factory, L"resourcebar", L"ref resourcefoo"));
	EXPECT_EQ(static_cast<int>(foo.flags.bind), kShaderResource);
	EXPECT_EQ(env.deferred_flags.size(), 1u);
	EXPECT_TRUE(env.deferred_flags[0].src == &foo);
	EXPECT_TRUE(env.deferred_flags[0].dst == &bar);
}

static void TestReferenceToPoolWithoutTemplateIsRejected()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	env.resources[L"resourcefoo"];
	env.pools[L"poolbar"];
	env.pool_has_template = false;

	EXPECT_TRUE(!ParseLine(env, factory, L"poolbar[$x]", L"ref resourcefoo"));
	EXPECT_TRUE(factory.copies.empty());
	EXPECT_TRUE(env.deferred_flags.empty());
}

static void TestMergeUsageFlags()
{
	ResourceUsageFlags flags;
	ResourceUsageFlags extra;
	extra.bind = CustomResourceBindFlags::SHADER_RESOURCE;
	extra.misc = ResourceMiscFlags::BUFFER_STRUCTURED;

	EXPECT_TRUE(MergeUsageFlags(flags, extra) == UsageFlagsResult::ADDED);
	EXPECT_EQ(static_cast<int>(flags.bind), kShaderResource);

	ResourceUsageFlags constant_buffer;
	constant_buffer.bind = CustomResourceBindFlags::CONSTANT_BUFFER;
	EXPECT_TRUE(MergeUsageFlags(flags, constant_buffer) == UsageFlagsResult::CONSTANT_BUFFER_ADDED_TO_OTHER_FLAGS);
	EXPECT_EQ(static_cast<int>(flags.bind), kShaderResource);

	ResourceUsageFlags only_constant_buffer;
	EXPECT_TRUE(MergeUsageFlags(only_constant_buffer, extra) == UsageFlagsResult::ADDED);
	only_constant_buffer.bind = CustomResourceBindFlags::INVALID;
	EXPECT_TRUE(MergeUsageFlags(only_constant_buffer, constant_buffer) == UsageFlagsResult::ADDED);
	EXPECT_EQ(static_cast<int>(only_constant_buffer.bind), kConstantBuffer);
	EXPECT_EQ(static_cast<int>(only_constant_buffer.misc) & static_cast<int>(ResourceMiscFlags::BUFFER_STRUCTURED), 0);
	EXPECT_TRUE(MergeUsageFlags(only_constant_buffer, extra) == UsageFlagsResult::OTHER_FLAGS_ADDED_TO_CONSTANT_BUFFER);
	EXPECT_EQ(static_cast<int>(only_constant_buffer.bind), kConstantBuffer);
}

int main()
{
	TestStaticPoolSource();
	TestSourceWithOptions();
	TestSourceRejected();
	TestUnknownOptionWarningOrder();
	TestOneUnknownOptionWarns();
	TestCopyTypeGuess();
	TestReferenceCarriesDestinationFlags();
	TestReferenceBetweenResourcesDefersPropagation();
	TestReferenceToPoolWithoutTemplateIsRejected();
	TestMergeUsageFlags();
	return 0;
}
