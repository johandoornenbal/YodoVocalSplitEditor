# YODO Vocal Split Editor

An Apple Silicon VST3 for finding breaths, clicks and other mouth noises on a REAPER vocal track. Review the detections and split the original items at the edges of the accepted ranges. The split pieces stay on the track for further editing.

![YODO Vocal Split Editor showing breath, click, and mouth noise detections with their time ranges and confidence scores](docs/vocal-split-editor.png)

*Plugin review screen after scanning a synthetic example.*

## Install on a Mac

1. Close REAPER. Install the Xcode Command Line Tools with `xcode-select --install` and install CMake 3.22 or later, for example with `brew install cmake`.
2. From a native Apple Silicon terminal, run:

   ```bash
   git clone https://github.com/johandoornenbal/YodoVocalSplitEditor.git
   cd YodoVocalSplitEditor
   bash scripts/build-sign-install-mac.sh
   ```

The installer builds, tests, ad-hoc signs and verifies the VST3 before installing it to `~/Library/Audio/Plug-Ins/VST3`. It also copies `Yodo Split Vocal Artifacts.lua` into `Scripts/YODO/VocalSplitEditor` in the REAPER resource folder. The plugin registers the action when you apply your first split. If you have yet to launch REAPER, launch it once and run `bash scripts/build-sign-install-mac.sh --install-reaper-action` to install the action.

To install a signed bundle from GitHub Actions, extract the archive and run `bash scripts/build-sign-install-mac.sh --install-only "YODO Vocal Split Editor.vst3"` from the extracted folder. Run the installer with `--help` for build, installation and REAPER resource path overrides.

## Scan and split

1. Add **VST3: YODO Vocal Split Editor** as a track FX on the vocal track. Stop the transport and click **Scan Track**. It reads the active audio take of each unlocked, unmuted item on that track before FX. The VST3 passes playback through at unity.
2. Review the artifact type, project start and end times, and confidence score. Lower **Minimum confidence** to see more candidates. Scores rank the detector's confidence on a 0–100 scale. They are heuristic scores and have no probability calibration.
3. Double-click a row or choose **Locate** to move the edit cursor just before that range. Play it from REAPER to audition it. Use **Skip** or **Include** on the selected row to control which visible detections will be split.
4. Stop the transport and click **Split Accepted**. Small margins keep the artifact inside the isolated piece. Overlapping ranges in the same item are combined. REAPER’s normal item-split behavior applies, and the operation is a single undo step. An edit that changes the project requires a fresh scan.

The detector uses changes in level, transient shape, spectral balance and periodicity. A close-miked solo vocal is the intended input. Consonants, room noise and breaths over words can be ambiguous, so audition detections before splitting. A split can affect every take in a multi-take item even though only its active take is analyzed.

## Build and test

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel 3
ctest --test-dir build --output-on-failure
```

The detector tests cover synthetic voiced passages, breaths, clicks, short mouth noise, silence, stereo polarity, chunk boundaries and merging overlapping ranges. Mock REAPER tests cover mapping detections to project time, rejecting stale scans and keeping splits on the intended items. The split-action test runs when Lua 5.3 or later is available. To use a local JUCE 8.0.12 checkout, pass `-DJUCE_PATH=/path/to/JUCE` when configuring.

Built with [JUCE 8](https://github.com/juce-framework/JUCE) and REAPER's [VST3 host interface](https://github.com/justinfrankel/reaper-sdk/blob/main/sdk/reaper_vst3_interfaces.h).
