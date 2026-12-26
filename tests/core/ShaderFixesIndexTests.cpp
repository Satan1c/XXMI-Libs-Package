#include "Core/ShaderText.h"
#include "tests/test_support.h"

using namespace xxmi::core;

int main()
{
	// Before the first rebuild nothing is known, so every probe goes to the file system:
	{
		const ShaderFixesIndex index;

		EXPECT_TRUE(index.MayContain(L"ShaderFixes\\0123456789abcdef-ps_replace.txt"));
	}

	// A rebuilt index answers from the listed names, whatever the case or the separator:
	{
		ShaderFixesIndex index;
		index.Rebuild({L"0123456789ABCDEF-ps_replace.txt", L"readme.md"});

		EXPECT_EQ(index.Size(), 2u);
		EXPECT_TRUE(index.MayContain(L"ShaderFixes\\0123456789abcdef-ps_replace.txt"));
		EXPECT_TRUE(index.MayContain(L"C:/game/ShaderFixes/0123456789abcdef-PS_replace.txt"));
		EXPECT_TRUE(index.MayContain(L"README.MD"));
		EXPECT_FALSE(index.MayContain(L"ShaderFixes\\0123456789abcdef-ps_replace.bin"));
		EXPECT_FALSE(index.MayContain(L"ShaderFixes\\fedcba9876543210-vs.txt"));
	}

	// A directory listed empty rules every shader out:
	{
		ShaderFixesIndex index;
		index.Rebuild({});

		EXPECT_FALSE(index.MayContain(L"ShaderFixes\\0123456789abcdef-ps.txt"));
	}

	// Files written by this process are recorded, only while the index is valid:
	{
		ShaderFixesIndex index;
		index.Add(L"ShaderFixes\\0123456789abcdef-ps.bin");
		EXPECT_EQ(index.Size(), 0u);

		index.Rebuild({});
		index.Add(L"ShaderFixes\\0123456789abcdef-ps.bin");

		EXPECT_EQ(index.Size(), 1u);
		EXPECT_TRUE(index.MayContain(L"ShaderFixes\\0123456789ABCDEF-ps.bin"));
	}

	// A rebuild drops files that are gone:
	{
		ShaderFixesIndex index;
		index.Rebuild({L"a.txt"});
		index.Rebuild({L"b.txt"});

		EXPECT_FALSE(index.MayContain(L"dir\\a.txt"));
		EXPECT_TRUE(index.MayContain(L"dir\\b.txt"));
	}

	// A file written between the listing and the swap is not lost:
	{
		ShaderFixesIndex index;
		index.Rebuild({L"a.txt"});

		index.BeginRebuild();
		index.Add(L"dir\\new.bin");
		index.Rebuild({L"a.txt"});

		EXPECT_TRUE(index.MayContain(L"dir\\new.bin"));
		EXPECT_EQ(index.Size(), 2u);
	}

	// Adds from before an overlapping rebuild's scan stay until every rebuild has ended,
	// and are dropped after, so the next rebuild forgets files that are gone:
	{
		ShaderFixesIndex index;
		index.Rebuild({});

		index.BeginRebuild();
		index.Add(L"early.bin");
		index.BeginRebuild();
		index.Rebuild({});
		index.Add(L"late.bin");
		index.Rebuild({});

		EXPECT_TRUE(index.MayContain(L"early.bin"));
		EXPECT_TRUE(index.MayContain(L"late.bin"));

		index.Rebuild({});

		EXPECT_FALSE(index.MayContain(L"early.bin"));
	}

	// A failed listing ends the rebuild too, and an add during it does not outlive it:
	{
		ShaderFixesIndex index;
		index.Rebuild({});

		index.BeginRebuild();
		index.Add(L"x.bin");
		index.Invalidate();
		index.Rebuild({});

		EXPECT_FALSE(index.MayContain(L"x.bin"));
	}

	// A failed listing goes back to probing and forgets the names:
	{
		ShaderFixesIndex index;
		index.Rebuild({L"a.txt"});
		index.Invalidate();

		EXPECT_EQ(index.Size(), 0u);
		EXPECT_TRUE(index.MayContain(L"dir\\other.txt"));
	}

	// The file that creating and reloading a shader use:
	{
		std::string tried;
		const auto load_only = [&tried](const std::string &file) {
			tried.clear();
			return LoadFirstShaderFix(
				[&](const bool hlsl) { const char *name = hlsl ? "B" : "b"; tried += name; return file == name; },
				[&](const bool hlsl) { const char *name = hlsl ? "T" : "t"; tried += name; return file == name; });
		};

		EXPECT_TRUE(load_only("B"));
		EXPECT_EQ(tried, "B");
		EXPECT_TRUE(load_only("T"));
		EXPECT_EQ(tried, "BT");
		EXPECT_TRUE(load_only("b"));
		EXPECT_EQ(tried, "BTb");
		EXPECT_FALSE(load_only("none"));
		EXPECT_EQ(tried, "BTbt");
	}

	return 0;
}
