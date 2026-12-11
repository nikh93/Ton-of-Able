/* <strings.h> for compilers without it (MSVC), for the setBfree sources. */
#ifndef JAMFOUNDRY_MSVC_STRINGS_H
#define JAMFOUNDRY_MSVC_STRINGS_H
#include <string.h>
#define strcasecmp _stricmp
#define strncasecmp _strnicmp
#endif
