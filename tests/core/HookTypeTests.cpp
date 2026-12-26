// The [Loader] hook_proc values of the console injector.
#include "Injector/HookType.h"
#include "tests/test_support.h"

static void TestNames()
{
	EXPECT_EQ(parse_hook_type("WH_CBT").value_or(-100), 5);
	EXPECT_EQ(parse_hook_type("wh_cbt").value_or(-100), 5);
	EXPECT_EQ(parse_hook_type("WH_MSGFILTER").value_or(-100), -1);
	EXPECT_EQ(parse_hook_type("WH_CALLWNDPROC").value_or(-100), 4);
	EXPECT_EQ(parse_hook_type("WH_CALLWNDPROCRET").value_or(-100), 12);
	EXPECT_EQ(parse_hook_type("WH_MOUSE_LL").value_or(-100), 14);
}

static void TestNumbers()
{
	EXPECT_EQ(parse_hook_type("5").value_or(-100), 5);
	EXPECT_EQ(parse_hook_type("0").value_or(-100), 0);
	EXPECT_EQ(parse_hook_type("-1").value_or(-100), -1);
}

static void TestOtherTextIsRejected()
{
	for (const char *text : {"", "-", "CBT", "WH_CB", "WH_CBTX", "5x", "5 ; WH_CBT", " 5", "0x5", "99999999999"})
		EXPECT_FALSE(parse_hook_type(text).has_value());
}

int main()
{
	TestNames();
	TestNumbers();
	TestOtherTextIsRejected();
	return 0;
}
