// Commit des Builds. tools/build-xp.ps1 schreibt obj/gen/gamefixes_version.h vor jedem Build.
#pragma once

#if __has_include("gamefixes_version.h")
#include "gamefixes_version.h"
#endif

#ifndef GAMEFIXES_COMMIT
#define GAMEFIXES_COMMIT "unbekannt"
#endif
