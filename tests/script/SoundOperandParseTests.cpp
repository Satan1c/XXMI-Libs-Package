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
	return ParseSoundOperand(env, token, &ini_namespace, out);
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
		EXPECT_TRUE(parsed.sound == &env.sounds[L"soundfoo"]);
	}
}

static void TestOwnNamespaceWinsOverTheGlobalSound()
{
	RecordingParseEnvironment env;
	AddSound(env, L"soundfoo");
	AddSound(env, L"sound\\mod\\foo");
	ParsedSoundOperand parsed;

	EXPECT_TRUE(Parse(env, L"soundfoo->volume", &parsed));
	EXPECT_TRUE(parsed.sound == &env.sounds[L"sound\\mod\\foo"]);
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
	EXPECT_TRUE(parsed.sound == nullptr);
	EXPECT_TRUE(env.warnings.empty());
}

int main()
{
	TestEveryPropertyName();
	TestOwnNamespaceWinsOverTheGlobalSound();
	TestRejectedTokens();
	return 0;
}
