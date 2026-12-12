#include "../../Core/ClipToLines.h"
#include "tests/test_support.h"

using xxmi::ClipToLines;

int main()
{
	const std::wstring text = L"one\ntwo\nthree\n";

	EXPECT_TRUE(ClipToLines(text, 1) == L"one");
	EXPECT_TRUE(ClipToLines(text, 2) == L"one\ntwo");

	// The trailing newline ends the last line, so it is clipped like any other:
	EXPECT_TRUE(ClipToLines(text, 3) == L"one\ntwo\nthree");

	// Text with fewer lines than allowed comes back whole, even without a final newline:
	EXPECT_TRUE(ClipToLines(text, 4) == text);
	EXPECT_TRUE(ClipToLines(L"one\ntwo", 5) == L"one\ntwo");
	EXPECT_TRUE(ClipToLines(L"", 3).empty());

	// Empty lines count:
	EXPECT_TRUE(ClipToLines(L"\n\nx\n", 2) == L"\n");
	EXPECT_TRUE(ClipToLines(L"\n\nx\n", 1).empty());

	EXPECT_TRUE(ClipToLines(text, 0).empty());
}
