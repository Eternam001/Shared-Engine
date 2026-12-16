#pragma once

#include "windows_api.h"

namespace shared_engine {

LONG CALLBACK VehCrashDiagnostic(PEXCEPTION_POINTERS info);

} // namespace shared_engine
