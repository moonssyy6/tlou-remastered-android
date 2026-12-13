# TLOU II A56 Lite — bring-up
Independent experimental branch; the working TLOU Remastered app is untouched.
No game files, proprietary shaders or patched executables belong in GitHub.
No playable APK is currently available. Do not reuse TLOU1 executable patches:
the exact TLOU2 executable hash and imports must be inspected first.
The PS4 version is the storage-first target. Preserve Brazilian Portuguese,
core archives, cinematics and saves. A filename alone never proves optionality.
The initial engineering defaults to investigate are 540p, 30 FPS, system Vulkan
on Xclipse, no frame generation, and limited compilation concurrency. These are
targets, not implemented game-specific patches or verified results.
The read-only inventory tool works with an extracted legitimate PS4 copy:
`python3 tlou2-lite/inspect_dump.py /path/to/game > report.json`.
It reports executable hash, metadata, sizes and possible language candidates;
it cannot certify gameplay or authorize deletion. Do not download the full game
solely for this experiment. Preserve TLOU1 and personal files.
CI tests synthetic metadata only. A future runtime build requires the actual
TLOU2 executable profile, working PS4 library imports and graphics translation.
