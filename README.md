# SHIVAKMAX (test build v0.1)

A loop splitter + pad sampler plugin for FL Studio (Windows, VST3).

Drop in a loop -> it splits it by sound into kick / snare / hats / melody+other,
cuts single hits out of each, and puts them on 16 pads you can play.

## Get the plugin (no programming needed)

You only need a free GitHub account. GitHub builds the plugin for you in the cloud.

1. Go to github.com, sign in, click **+** (top right) -> **New repository**.
   Name it `shivakmax`, keep it Public (or Private), click **Create repository**.
2. On the new repository page click **uploading an existing file**.
3. Unzip this project on your PC. Open the unzipped `SHIVAKMAX` folder and drag
   **everything inside it** (the `Source` folder, `tests` folder, `.github` folder,
   `CMakeLists.txt`, ...) into the GitHub page. Click **Commit changes**.
   - If the `.github` folder did not upload: click **Add file -> Create new file**,
     type `.github/workflows/build.yml` as the name, paste the contents of that
     file from the zip, and commit.
4. Click the **Actions** tab. A build called "Build SHIVAKMAX (Windows)" starts by itself.
   Wait about 10 to 15 minutes until it has a green tick.
   (If it shows a red X: open it and send me a screenshot of the error. This is normal
   for a first build and I will fix it.)
5. Click the finished build, scroll down to **Artifacts**, download **SHIVAKMAX-Windows**.

## Install in FL Studio

1. Unzip the download. Copy the folder **SHIVAKMAX.vst3** into
   `C:\Program Files\Common Files\VST3`
2. In FL Studio: **Options -> Manage plugins -> Find installed plugins** (scan).
3. Add it from the plugin list (it is an instrument, like a sampler).

## Use it

- Drag a WAV loop onto the plugin window, or press **LOAD LOOP**.
- Wait for the bar to finish (a few seconds for a short loop).
- Click pads, or play notes **C3 to D#4** (MIDI 36 to 51) from the FL piano roll.
- Top row = kicks, then snares, hats, melody/other.
- Each pad has GAIN, PITCH and REVERSE on the right side.
- **EXPORT ALL** saves the samples and the 4 full stems into
  `Documents\SHIVAKMAX Export\<loop name>`.

## Known limits of v0.1

- Separation uses signal processing, not an AI model, so it is not as clean as Moises.
- Only the first 30 seconds of a loop are used. WAV files work best.
- Settings and samples are not saved inside the FL project yet. Load the loop again
  after re-opening a project (or use EXPORT ALL and load the samples in FL).
- No waveform view, auto-MIDI or choke groups yet.
- JUCE (the framework) is free for personal testing. Check its license before selling.

## For developers

`tests/test_separator.cpp` tests the separation engine without JUCE:
`g++ -O2 -std=c++17 tests/test_separator.cpp Source/Separator.cpp -ISource -o test_separator`
