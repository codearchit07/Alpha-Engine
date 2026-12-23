#pragma once
// =============================================================================
// Runtime/ScriptCatalog.h  --  boot-time script loading (replaces scripts.json / ScriptManifest)
// =============================================================================
// Which scripts exist is no longer listed anywhere: the scripts folder IS the list.
//   * Shipped build:  assets/scripts/game.gsrc (+ game.gsrc.api)  -- the compiled program, loaded as is. No .gs source ships.
//   * Development:    assets/scripts/*.gs (one flat folder; sub-folders such as scripts/examples are NOT compiled) are compiled together
//                     once at boot, and the result is also written to
//                         <deviceDir>/files/scripts/game.gsrc   and   game.gsrc.api
//                     -- copy those two files into assets/scripts/ and delete the .gs files to ship compiled scripts.
// Which scripts run on which node is decided by the scene files: <Script alpha:src="res://scripts/PlayerMover.gsrc"/> (the .gs / .gsrc
// extension is ignored: the file NAME is the script class). See world/SceneParseV2.h and docs/SCENE_FORMAT.md.
namespace ScriptCatalog {

// Registers the script API, then loads or compiles the scripts. Call on the simulation thread with no lock held (it is slow).
// `deviceDir` = the app's external data directory (".../Android/data/<package>"); only used to write the compiled bundle.
bool Compile(const char* deviceDir);

}
