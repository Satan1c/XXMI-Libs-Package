#include "ExpressionNode.h"

namespace xxmi {

bool optimise_expression(ExpressionNodePtr &root)
{
	ExpressionNodePtr replacement;

	const bool progress = root->optimise(&replacement);

	if (replacement)
		root = replacement;

	return progress;
}

}
