// Shared by the app's parts: the log, the clock, pictures it takes of itself.
#pragma once
#include <string>

// Where the game's files, settings, log and reports are. Test builds only may name another folder (BF_TEST_DATA,
// tools/build.ps1 -DataDir), to try a fresh card without moving the owner's files.
#ifdef BF_TEST_DATA
#define DATA_DIR BF_TEST_DATA
#else
#define DATA_DIR "ux0:data/bf1942"
#endif

float now_ms();
void plog(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
void log_memory(const char* when);
void save_frame(const std::string& name);

// The release's number, as the reports carry it.
#define PORT_VERSION "1.0"
// Where players post reports (the owner, 2027-01-01: "Use the issues page"), as the pages and the reports' README
// say it. The page is public, so they say that too.
#define REPORT_TO "github.com/edhogan1224/bf1942-vita/issues"
extern std::string g_last_report;  // the last session's report, if one was kept at this start: the menu says so once
