// tests/core/SubresourceTrackingTests.cpp
#include "../../Core/SubresourceTracking.h"
#include "tests/test_support.h"

using namespace xxmi;

int main()
{
	// CalcSubresource matches D3D11CalcSubresource:
	EXPECT_EQ(SubresourceTracking::CalcSubresource(2, 3, 4), static_cast<uint32_t>(2 + 3 * 4)); // 14

	// GetSubresourceIndex: out-of-range inputs return UINT_MAX:
	{
		SubresourceTracking t;
		t.InitializeSubresourceTracking(4, 2, false);
		EXPECT_EQ(t.GetSubresourceIndex(2, 1), static_cast<uint32_t>(2 + 1 * 4)); // 6
		EXPECT_EQ(t.GetSubresourceIndex(4, 0), UINT32_MAX);  // mip >= mip_levels
		EXPECT_EQ(t.GetSubresourceIndex(0, 2), UINT32_MAX);  // slice >= array_size
	}

	// Initialize with uploaded data marks everything initialized:
	{
		SubresourceTracking t;
		t.InitializeSubresourceTracking(2, 2, true); // 4 subresources
		EXPECT_EQ(t.subresource_generations.size(), static_cast<size_t>(4));
		for (uint32_t i = 0; i < 4; i++)
			EXPECT_TRUE(t.IsSubresourceUploaded(i));
	}

	// Initialize without data leaves everything uninitialized:
	{
		SubresourceTracking t;
		t.InitializeSubresourceTracking(2, 2, false);
		for (uint32_t i = 0; i < 4; i++)
			EXPECT_FALSE(t.IsSubresourceUploaded(i));
	}

	// ProcessSubresourceUpdate: full upload initializes; discard clears all:
	{
		SubresourceTracking t;
		t.InitializeSubresourceTracking(2, 2, false);
		t.ProcessSubresourceUpdate(1, true, false);
		EXPECT_TRUE(t.IsSubresourceUploaded(1));
		EXPECT_FALSE(t.IsSubresourceUploaded(0));

		t.ProcessSubresourceUpdate(0, false, true); // discard
		EXPECT_FALSE(t.IsSubresourceUploaded(1)); // discard cleared it
		EXPECT_FALSE(t.IsSubresourceUploaded(0)); // partial + discard -> not set
	}

	// ProcessResourceCopy: matching layout copies init state; mismatched clears:
	{
		SubresourceTracking src, dst;
		src.InitializeSubresourceTracking(2, 2, true);
		dst.InitializeSubresourceTracking(2, 2, false);
		dst.ProcessResourceCopy(&src);
		for (uint32_t i = 0; i < 4; i++)
			EXPECT_TRUE(dst.IsSubresourceUploaded(i));

		SubresourceTracking mismatched;
		mismatched.InitializeSubresourceTracking(3, 2, true); // different mip count
		dst.ProcessResourceCopy(&mismatched);
		for (uint32_t i = 0; i < 4; i++)
			EXPECT_FALSE(dst.IsSubresourceUploaded(i));
	}

	// ProcessSubresourceCopy: source-initialized copy marks the destination;
	// an uninitialized source leaves it zero; discard clears everything:
	{
		SubresourceTracking t;
		t.InitializeSubresourceTracking(2, 2, false);

		// Initialized source, full destination: marks it uploaded.
		t.ProcessSubresourceCopy(1, true, true, false);
		EXPECT_TRUE(t.IsSubresourceUploaded(1));

		// Uninitialized source zeroes the destination (even after a prior upload):
		t.ProcessSubresourceCopy(1, false, true, false);
		EXPECT_FALSE(t.IsSubresourceUploaded(1));

		// Discard clears all subresources before the copy is applied:
		t.ProcessSubresourceCopy(1, true, true, true);
		EXPECT_TRUE(t.IsSubresourceUploaded(1)); // re-marked by this very copy
		t.ProcessSubresourceCopy(2, true, true, true); // discard + mark
		EXPECT_FALSE(t.IsSubresourceUploaded(1)); // cleared by the second copy's discard
		EXPECT_TRUE(t.IsSubresourceUploaded(2));
	}

	// ProcessGenerateMips: generated mips initialized only when source mip is:
	{
		SubresourceTracking t;
		t.InitializeSubresourceTracking(4, 1, false); // 4 mips, 1 slice
		t.ProcessSubresourceUpdate(0, true, false);   // mip 0 initialized
		t.ProcessGenerateMips(0, 4, 0, 1);            // generate mips 1..3
		EXPECT_TRUE(t.IsSubresourceUploaded(1));
		EXPECT_TRUE(t.IsSubresourceUploaded(2));
		EXPECT_TRUE(t.IsSubresourceUploaded(3));
	}

	return 0;
}
