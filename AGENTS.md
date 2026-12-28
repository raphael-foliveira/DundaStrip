# Working on DundaStrip

DundaStrip is a mixing tool designed for speed, flexibility and musical
results. Prioritize ergonomics, predictable signal flow, sonic quality and
low CPU consumption. Every additional control and processing stage should
justify its presence.

## Keep the design simple

- Weigh each feature's mixing benefit against its CPU cost and the space
  it takes on screen. Extend existing processing paths where practical.
  Keep the plug-in self-contained and add dependencies only when the
  benefit justifies the maintenance cost.
- Preserve the sound of existing algorithms unless a change is requested.
  Before adding automatic gain compensation, check whether it masks the
  intended effect of driving a stage harder.
- Preserve the measured EQ data in `PinkCalibration.h` and
  `BellCalibration.h`. Compare EQ changes with reference curves across
  gain and frequency settings. Console markings can differ from the
  measured response.

## Protect the audio thread

DundaStrip is a Windows x64 VST3 channel strip. A mix can run dozens of
instances, so the cost of a default strip with the editor closed matters.
See [PR #1](https://github.com/raphael-foliveira/DundaStrip/pull/1) for the
original performance work. Zero Latency is now a toggle in the same plug-in.

- Keep work reachable from `Processor::process` bounded. Preallocate buffers
  and keep locks, logging, file I/O and UI calls out of the audio callback.
- In `Plugin.cpp`, visit only the automation queues supplied by the host.
  Skip queue scans until the next event offset. Apply all points due at
  that offset before processing the sample, including simultaneous changes.
- In `Dsp.h`, update coefficients in `Settings::update` only when their
  inputs change. Include every dependency in the cache check. Test sample
  rate changes, mode switches and edits made while a module is disabled.
- Skip steady-state flat EQs and inactive nonlinear work. Preserve the
  transition back to flat, drain FIR residuals and keep dry history aligned.
  Check bypass and re-enable with audio already in flight.

## Preserve host and editor behavior

- Normal mode reports and produces 40 samples of delay even in bypass or
  with oversampling off. Zero Latency uses 1x for playback and render with
  zero delay. Drive and Clip use the selected Live/Render rate. When
  oversampling is enabled, FET saturation runs at 2x and borrows eight
  samples from those stages. Keep detection at the host rate. Test impulse
  alignment in both modes and with all three stages active.
- Keep parameter IDs stable in `Params.h` and reserve retired IDs. Migrate
  older states in `Plugin.cpp` when stored values change meaning. Test
  preset recall and normalized host automation separately.
- Keep controls readable and visual feedback close to the relevant control.
  Avoid redundant labels, decoration and duplicate controls.
- Preserve mouse gestures. Test pressing and releasing Ctrl and Alt during
  an EQ drag without releasing the mouse button or making the band jump.
- Keep meter polling independent of the slower spectrum updates in
  `Editor.cpp`. Check that the GR needle stays live while dragging FET Input.

## Verify changes

Follow [Rebuild and verify](README.md#rebuild-and-verify) for the Release
build, SDK validator and CTest commands. Extend `SignalPath` for DSP changes
and `Editor` for host or UI behavior. `DspCpuTests.h` checks cached settings
against fresh calculations and verifies bypassed FIR history. It does
not measure CPU time.

For audio changes, check mono and stereo, channel isolation and stereo
linking where applicable. Vary sample rate, block size and oversampling.
Automate transitions and check for clicks, discontinuities, non-finite
samples and unexpected level changes. For dynamics and saturation, try
both sharp transients such as a solo snare and sustained material.

For performance work, compare warmed-up Release builds on the same machine
with identical audio and automation. Start with 32 stereo instances at
48 kHz and 64 samples per block. Measure the default strip and the affected
processing separately. Report median block time, settings and test setup.
For sound-preserving optimizations, compare output samples and meters
against the baseline through routing changes, automation and bypass.

## Install and release

- Before replacing a local installation, back up the complete
  `DundaStrip.vst3` bundle outside the host's plug-in scan paths.
- For releases, keep the version in `CMakeLists.txt`, the processor and
  controller in `Plugin.cpp`, the editor footer in `Editor.cpp` and the
  update notes in `README.md` in sync. Document changes to session recall.
- Publish a release only when explicitly requested.
