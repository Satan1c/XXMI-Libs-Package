// Sound operand tokens: the sound a name finds, preferring the ini's own namespace, and the property read from it.
#include "Script/Commands/TargetParse.h"
#include "tests/script/RecordingParseEnvironment.h"
#include "tests/test_support.h"

using namespace xxmi;

namespace {

const std::wstring ini_namespace = L"mod";

void AddSound(RecordingParseEnvironment &env, const std::wstring &key)
{
	env.sounds[key].name = key;
}

bool Parse(RecordingParseEnvironment &env, const std::wstring &token, ParsedSoundOperand *out)
{
	return ParseSoundOperand(env, token, &ini_namespace, nullptr, out);
}

void AddPools(RecordingParseEnvironment &env)
{
	env.pools[L"poolfoo"].name = L"PoolFoo";
	env.pools[L"poolstatic"].name = L"PoolStatic";
	env.static_pools.insert(L"poolstatic");
	env.pools[L"poolf"].name = L"PoolF";
	env.filter_pools.insert(L"poolf");
	env.filters[L"filtera"].name = L"FilterA";
}

}

static void TestEveryPropertyName()
{
	RecordingParseEnvironment env;
	AddSound(env, L"soundfoo");

	const struct { const wchar_t *token; SoundProperty property; } cases[] = {
		{L"soundfoo->position", SoundProperty::POSITION},
		{L"soundfoo->length", SoundProperty::LENGTH},
		{L"soundfoo->playing", SoundProperty::PLAYING},
		{L"soundfoo->status", SoundProperty::STATUS},
		{L"soundfoo->Status", SoundProperty::STATUS},
		{L"soundfoo->speed", SoundProperty::SPEED},
		{L"soundfoo->volume", SoundProperty::VOLUME},
	};

	for (const auto &entry : cases) {
		ParsedSoundOperand parsed;

		EXPECT_TRUE(Parse(env, entry.token, &parsed));
		EXPECT_TRUE(parsed.property == entry.property);
		EXPECT_TRUE(parsed.target.sound == &env.sounds[L"soundfoo"]);
	}
}

static void TestOwnNamespaceWinsOverTheGlobalSound()
{
	RecordingParseEnvironment env;
	AddSound(env, L"soundfoo");
	AddSound(env, L"sound\\mod\\foo");
	ParsedSoundOperand parsed;

	EXPECT_TRUE(Parse(env, L"soundfoo->volume", &parsed));
	EXPECT_TRUE(parsed.target.sound == &env.sounds[L"sound\\mod\\foo"]);
}

static void TestRejectedTokens()
{
	RecordingParseEnvironment env;
	AddSound(env, L"soundfoo");
	ParsedSoundOperand parsed;

	EXPECT_TRUE(!Parse(env, L"soundfoo", &parsed));
	EXPECT_TRUE(!Parse(env, L"soundfoo->pitch", &parsed));
	EXPECT_TRUE(!Parse(env, L"soundbar->volume", &parsed));
	EXPECT_TRUE(!Parse(env, L"->volume", &parsed));
	EXPECT_TRUE(parsed.target.sound == nullptr);
	EXPECT_TRUE(env.warnings.empty());
}

static void TestEveryPropertyOfAnIndexedElement()
{
	const struct { const wchar_t *member; SoundProperty property; } cases[] = {
		{L"->position", SoundProperty::POSITION},
		{L"->length", SoundProperty::LENGTH},
		{L"->playing", SoundProperty::PLAYING},
		{L"->status", SoundProperty::STATUS},
		{L"->speed", SoundProperty::SPEED},
		{L"->volume", SoundProperty::VOLUME},
	};

	for (const auto &entry : cases) {
		RecordingParseEnvironment env;
		AddPools(env);
		ParsedSoundOperand parsed;

		EXPECT_TRUE(Parse(env, std::wstring(L"poolfoo[$i + 1]") + entry.member, &parsed));
		EXPECT_TRUE(parsed.property == entry.property);
		EXPECT_TRUE(parsed.target.sound == nullptr);
		EXPECT_TRUE(parsed.target.element->pool == &env.pools[L"poolfoo"]);
		EXPECT_EQ(EvaluateParsed(*parsed.target.element->pool_dynamic_index), 4.0f);
		EXPECT_TRUE(env.warnings.empty());
	}
}

static void TestAStaticIndexIsReadNotAssigned()
{
	RecordingParseEnvironment env;
	AddPools(env);
	ParsedSoundOperand parsed;

	EXPECT_TRUE(Parse(env, L"poolstatic[2]->volume", &parsed));
	EXPECT_EQ(parsed.target.element->static_pool_index.value(), 2.0f);
	EXPECT_EQ(env.static_resource_calls.size(), 1u);
	EXPECT_FALSE(env.static_resource_calls[0].is_assignment);
}

static void TestElementsOfAFilterPool()
{
	RecordingParseEnvironment env;
	AddPools(env);
	ParsedSoundOperand key, match;

	EXPECT_TRUE(Parse(env, L"poolf[filtera]->volume", &key));
	EXPECT_TRUE(key.target.element->pool_filter == &env.filters[L"filtera"]);

	EXPECT_TRUE(Parse(env, L"poolf->match(ps-t0)->volume", &match));
	EXPECT_TRUE(match.target.element->spec.pool_match);
	EXPECT_TRUE(match.property == SoundProperty::VOLUME);
	EXPECT_TRUE(env.warnings.empty());
}

static void TestPoolTokensThatNameNoElement()
{
	RecordingParseEnvironment env;
	AddPools(env);

	for (const wchar_t *token : {L"poolfoo->volume", L"poolfoo[*]->match(filtera)->volume", L"poolbar[$i]->volume",
			L"poolfoo[$i]->pitch", L"poolfoo[$i]", L"$poolfoo[$i]->volume"}) {
		ParsedSoundOperand parsed;

		EXPECT_TRUE(!Parse(env, token, &parsed));
	}

	EXPECT_TRUE(env.warnings.empty());
}

static void TestRangesOfAPool()
{
	for (const wchar_t *token : {L"poolfoo[*]->volume", L"poolfoo[$i:$x]->volume"}) {
		RecordingParseEnvironment env;
		AddPools(env);
		ParsedSoundOperand parsed;

		EXPECT_TRUE(Parse(env, token, &parsed));
		EXPECT_TRUE(parsed.target.NamesRange());
		EXPECT_TRUE(parsed.target.element->pool == &env.pools[L"poolfoo"]);
	}
}

int main()
{
	TestEveryPropertyName();
	TestOwnNamespaceWinsOverTheGlobalSound();
	TestRejectedTokens();
	TestEveryPropertyOfAnIndexedElement();
	TestAStaticIndexIsReadNotAssigned();
	TestElementsOfAFilterPool();
	TestPoolTokensThatNameNoElement();
	TestRangesOfAPool();
	return 0;
}
