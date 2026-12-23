#pragma once
// =============================================================================
// engine/Prefs.h  -  a tiny persisted key -> int store ("weapon.index" = 2).
// Lives in <base>/files/prefs.txt, so it survives the process being killed and restarted by Android (the Activity /
// process-death case, where nothing in memory survives). Scripts use Prefs.GetInt / Prefs.SetInt.
// Thread-safe: scripts call it from the simulation thread, onPause flushes from the GL thread.
// =============================================================================
namespace Prefs {
void init(const char* filePath);               // loads the file (idempotent: a second call keeps the loaded values)
int  getInt(const char* key, int def);
void setInt(const char* key, int value);       // writes the file through (a few bytes)
void flush();                                  // onPause: make sure the last values are on disk
}
