// Copyright 2026 ETF2L Contributors, Dave
//
// The DemoFiles of the system the extension is built for: WindowsDemoFiles
// on Windows, PosixDemoFiles everywhere else.

#ifndef DEMO_ADD_DATA_CORE_SYSTEM_DEMO_FILES_H
#define DEMO_ADD_DATA_CORE_SYSTEM_DEMO_FILES_H

#ifdef _WIN32
#include "core/windows_demo_files.h"
#else
#include "core/posix_demo_files.h"
#endif

namespace add {

#ifdef _WIN32
using SystemDemoFiles = WindowsDemoFiles;
#else
using SystemDemoFiles = PosixDemoFiles;
#endif

} // namespace add

#endif // DEMO_ADD_DATA_CORE_SYSTEM_DEMO_FILES_H
