# Release 1.1.0.0

- Reworked **Download All Versions** to resolve and download Minecraft and supported modloader artifacts directly into the launcher's ordinary shared caches. It no longer creates temporary or synthetic Minecraft instances or profile directories.
- Added a persistent downloaded-version registry backed by verified local artifact availability. Minecraft/modloader state includes the Minecraft parent version and is reconstructed from shared-cache files after restart.
- Changed **Disable Validation** to skip the launcher's normal automatic pre-launch update, validation, and download workflow. Launches use local files and fail clearly, without downloading, when required files are missing.
- Added a single **Disable Validation for this instance** checkbox inside the framed **Override global Disable Validation** group on the actual Instance Settings **Miscellaneous** tab.
- Removed README-linux-portable.txt` from Linux portable packaging, and its creation logic.
- Improved download cancellation feedback and handling: non-interruptible stages accept a deferred cancellation request, stop before subsequent download stages, and do not register a cancelled version as successfully downloaded. Modal progress dialogs now exit correctly when tasks abort.
- Added Windows/Linux Downloads-directory validation and Linux XDG user-directory handling. The home directory itself is not accepted as the default Downloads path.
- Improved Blocked Mods directory and file monitoring, including newly created subdirectories, changed matched-file contents, failed watcher registrations, and periodic fallback scanning.
- Corrected instance-group drag-and-drop ordering and balanced/reset role state in `VersionProxyModel`.
