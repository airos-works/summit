// What WebKit's CMake would write for WTF alone (WebKit's JSCOnly port) on
// Linux, for the engine files that need nothing else of WebKit.
#pragma once
#define USE_SUMMIT 1
#define ENABLE_C_LOOP 1
#define ENABLE_CONTENT_EXTENSIONS 1
#define ENABLE_DFG_JIT 0
#define ENABLE_FTL_JIT 0
#define ENABLE_JIT 0
#define ENABLE_WEBASSEMBLY 0
#define ENABLE_WK_WEB_EXTENSIONS 1
#define HAVE_GMTIME_R 1
#define HAVE_LOCALTIME_R 1
#define HAVE_MMAP 1
#define HAVE_TIMEGM 1
#define HAVE_TM_GMTOFF 1
#define HAVE_TM_ZONE 1
#define HAVE_VASPRINTF 1
