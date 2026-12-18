/* strings.h for MSVC, which fzy's match.c includes */
#pragma once
#include <string.h>
#define strcasecmp _stricmp
#define strncasecmp _strnicmp
