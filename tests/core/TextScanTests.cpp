#include "Core/Text.h"
#include "tests/test_support.h"

using namespace xxmi;

int main()
{
	unsigned value = 0;
	int length = 0;

	// Leading whitespace is skipped and %n reports the consumed length:
	EXPECT_EQ(ScanNumbers("  0x1F", "0x%x%n", &value, &length), 0);
	EXPECT_EQ(ScanNumbers("  0x1F", " 0x%x%n", &value, &length), 1);
	EXPECT_EQ(value, 31u);
	EXPECT_EQ(length, 6);

	// %x accepts its own 0x prefix, and the match count is the number of conversions stored:
	EXPECT_EQ(ScanNumbers("0x1F", "%x%n", &value, &length), 1);
	EXPECT_EQ(value, 31u);
	EXPECT_EQ(length, 4);

	// A partial match keeps what was stored and stops counting:
	unsigned first = 0, second = 7;
	int first_length = 0, second_length = 0;
	EXPECT_EQ(ScanNumbers("0x10 / zz", "0x%x%n / 0x%x%n", &first, &first_length, &second, &second_length), 1);
	EXPECT_EQ(first, 16u);
	EXPECT_EQ(first_length, 4);
	EXPECT_EQ(second, 7u);

	// No conversion at all reports 0, empty input reports EOF:
	EXPECT_EQ(ScanNumbers("zz", "%u%n", &value, &length), 0);
	EXPECT_EQ(ScanNumbers("", "%u%n", &value, &length), EOF);

	// A sign is accepted by %u and wraps like an unsigned conversion:
	EXPECT_EQ(ScanNumbers("-5", "%u%n", &value, &length), 1);
	EXPECT_EQ(value, static_cast<unsigned>(-5));

	float number = 0.0f;
	EXPECT_EQ(ScanNumbers("1.5e1x", "%f%n", &number, &length), 1);
	EXPECT_EQ(number, 15.0f);
	EXPECT_EQ(length, 5);

	// The wide overload reads the same input:
	EXPECT_EQ(ScanNumbers(L"scissor3_left", L"scissor%u_%n", &value, &length), 1);
	EXPECT_EQ(value, 3u);
	EXPECT_EQ(length, 9);

	// Text conversions would need a size argument, so they are refused before reading anything:
	char word[8] = "keep";
	EXPECT_EQ(ScanNumbers("abc", "%s", word), EOF);
	EXPECT_EQ(ScanNumbers("abc", "%c", word), EOF);
	EXPECT_EQ(ScanNumbers("abc", "%[a-c]", word), EOF);
	EXPECT_EQ(ScanNumbers(L"abc", L"%ls", word), EOF);
	EXPECT_EQ(ScanNumbers("abc", "%*s", word), EOF);
	EXPECT_EQ(word[0], 'k');

	// An escaped percent sign is not a conversion:
	EXPECT_EQ(ScanNumbers("5%", "%u%%%n", &value, &length), 1);
	EXPECT_EQ(length, 2);

	int list[3] = {0, 0, 0};
	EXPECT_EQ(ScanNumbers(L"1,2", L"%d,%d,%d", list + 0, list + 1, list + 2), 2);
	EXPECT_EQ(list[0], 1);
	EXPECT_EQ(list[1], 2);
	EXPECT_EQ(list[2], 0);
}
