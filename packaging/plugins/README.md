# Bundled third-party plugins

The release workflows take these files from here, so deleting an old GitHub release loses nothing.

- `windows/`: everything in it goes next to `JamFoundry.exe` in the Windows package (ZIP and installer). Today that is BYOD, Valhalla Supermassive and its factory presets (`Supermassive-Presets`, which the installer copies to ProgramData). To bundle another Windows VST3, drop it in this folder.
- The Linux package takes `ValhallaSupermassive.vst3` and `Supermassive-Presets` from `windows/` and runs Supermassive through yabridge.
- Licence texts that cannot be downloaded at build time are in `packaging/licenses/`.

Dragonfly Reverb, TONE3000 and FFmpeg are still downloaded from their own upstream releases at pinned versions.
The workflow adds the VC++ runtime DLLs that BYOD needs (it links the runtime dynamically).
