// SW2 front ends: the app updates itself from its GitHub releases (Settings > App > Updates).
// Stable = the newest full release; Preview = the newest release of any kind (experimental builds too).
// A check and a download run on a thread; the app polls status() and asks the player at each step.
#pragma once
#include <stdint.h>
#include <string>

namespace updater {
struct Config {
  std::string repo;       // "Rodpad/SW2PS2"
  std::string asset;      // "sw2ps2.nro": the release file to install
  std::string version;    // the running version (APP_VERSION, "1.7.0-exp.6")
  std::string selfPath;   // the running NRO (argv[0]), replaced by the update
  std::string userAgent;  // GitHub wants one: a generic app name ("SW2PS2-updater")
};
enum Channel { STABLE = 0, PREVIEW = 1 };
enum Phase { IDLE, CHECKING, CHECKED, DOWNLOADING, DOWNLOADED, FAILED };
struct Status {
  Phase phase = IDLE;
  std::string message;         // FAILED: what went wrong, for the player
  std::string latestVersion;   // CHECKED: the channel's newest, as "1.7.0-exp.6" (tag "v1.7.0-experimental.6")
  int compare = 0;             // CHECKED: newest against the running version: >0 newer, 0 the same, <0 older
  bool hasAsset = false;       // CHECKED: the release has the app's file
  uint64_t size = 0, got = 0;  // DOWNLOADING: bytes
};
void configure(const Config& c);
bool check(Channel ch);        // starts a check (false if one is running)
bool download();               // starts downloading the checked release to selfPath + ".update"
Status status();               // a copy, safe to read every frame
void reset();                  // back to IDLE (after the player answered)
void abort();                  // cancels a check or download in progress (its partial file is removed) and resets
// Swaps the downloaded file in for the running NRO (romfs must be closed first by the caller: it holds
// the file open). The old one is kept as selfPath + ".old" until cleanup(). false: nothing changed.
bool install(std::string& error);
void cleanup();                // at start: removes a previous update's leftovers
void stop();                   // at exit: cancels and waits for the thread
// Versions: "1.7.0-exp.6" / "v1.7.0-experimental.6" -> -1, 0, 1; and as players read them.
int compareVersions(const std::string& a, const std::string& b);
std::string friendlyVersion(const std::string& v);  // "1.7.0 Preview 6", "1.6.1"
}
