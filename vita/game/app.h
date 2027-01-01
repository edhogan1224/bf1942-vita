// Shared by the app's parts: the log, the clock, pictures it takes of itself.
#pragma once
#include <string>

#define DATA_DIR "ux0:data/bf1942"

float now_ms();
void plog(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
void log_memory(const char* when);
void save_frame(const std::string& name);

// The release's number, as the reports carry it.
#define PORT_VERSION "1.0"
// Where reports are to be sent, as the pages and the reports' README say it. Empty: "the port's maintainer".
#define REPORT_TO ""
extern std::string g_last_report;  // the last session's report, if one was kept at this start: the menu says so once
