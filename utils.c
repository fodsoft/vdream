#include "utils.h"

bool strequ(const char* a, const char* b) 
{
	if (a && !b || !a && b)
		return (false);
	else if (!a && !b)
		return (true);
	uint32_t pos = 0;
	while (true) 
	{
		if (a[pos] == '\0' || b[pos] == '\0')
			break;
		if (a[pos] != b[pos])
			return (false);
		pos++;
	}
	if (a[pos] == b[pos])
		return (true);
	return (false);
}
