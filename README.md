# DundaStrip

**A reorderable channel strip by DundasDSP for Windows x64 VST3 hosts.**

[Windows x64 VST3 v0.15.2](https://github.com/raphael-foliveira/DundaStrip/releases/download/v0.15.2/DundaStrip-0.15.2-Windows-x64.zip) · [Corresponding source with SDK](https://github.com/raphael-foliveira/DundaStrip/releases/download/v0.15.2/DundaStrip-0.15.2-Corresponding-Source.zip) · [Installation](#installation) · [Controls](#graphic-eq) · [Build from source](#rebuild-and-verify)

Drag the high-pass filter, low-pass filter, gate, two EQs, Drive, and compressor into any order. Input gain stays first and the output clipper stays last. Each EQ offers a [six-band Graphic EQ](#graphic-eq) and a [four-band Console EQ](#console-eq). Drive has its own matched high shelves for frequency-selective saturation.

![Graphic EQ A and Console EQ B beside each other](Example.png)

## Working with both EQs

EQ A sits on the left and EQ B on the right. When only one EQ is enabled, it automatically fills the panel. Re-enabling the other EQ in the signal chain restores the split view. Each EQ keeps its own processing model and selected band.

Click **Focus** on either side to give that EQ the whole panel. Switch between **A** and **B** while focused, then click **× Focus** beside those tabs to return to both EQs. These view changes leave both EQs processing in their original positions. Drag the grip under the EQs to adjust the panel height.

## First listen

On a drum loop, leave both EQs flat and switch on **Drive**. Choose **Soft** in the Drive header and start with 9 dB of drive. Leave the emphasis frequency at 3.50 kHz and drag the gain beside **Emph** up to +6 dB. Click **Emph** to compare the attack of the snare and cymbals with and without the shelves. Try negative gain to soften the top end going into the shaper.

## Drive modes

**Tanh** rounds peaks symmetrically. **Biased Tanh** saturates the two halves of the waveform differently, adding even harmonics. **Cubic** adds a third harmonic to a sine wave before the curve flattens. Push it harder for more odd harmonics. **Soft** and **Hard** use the same clipping curves as the output stage.

Drive stays at the same setting when you change modes. All five modes cover 0 to +36 dB. The wet level follows Tanh at the same Drive and emphasis settings, with a shared adjustment for both channels. Allow a moment for levels to settle when switching. Peak levels can still differ. Mix blends the dry and processed signals, and Trim adjusts the result.

![Biased Tanh with Graphic and Console EQs](BiasedTanh.png)

## Drive emphasis

The two small knobs beside **Emph** set the high shelf frequency (100 Hz to 16 kHz) and gain (±24 dB). Both accept dragging, mouse wheel, Shift for fine adjustments, double-click to type and Ctrl-click to reset. **Emph** toggles both shelves together and retains your values. New instances start at 0 dB and 3.50 kHz.

Positive emphasis pushes bright sounds into saturation earlier. All frequencies share the same shaper, so a strong cymbal hit can also reduce the bass underneath it. For extreme settings, start with Drive low and bring it up while listening to the full mix.

A +6 dB shelf before saturation gets a matching −6 dB shelf afterwards, with the same frequency and a fixed Q of 0.707. The shelves run at the selected internal sample rate for every mode and travel with Drive. The frequency is capped at 45% of the host sample rate. The inverse shelf acts on the difference the shaper creates, preserving the dry path. This cancels the linear EQ change while leaving the effect of saturation audible. Drive Mix and Trim follow the shelf pair.

Use EQ A and EQ B for broader tone shaping. For example, cut a boxy resonance before Drive and adjust the brightness independently afterwards. Moving either EQ anywhere in the chain leaves the emphasis pair intact.

## Signal flow

- Drag any middle tile to another position. Release to apply the preview. The small power icons bypass individual stages. Clicking an EQ tile also opens its controls.
- Input gain and the final clipper keep their positions. The knob in the Input tile spans ±24 dB. The **Ø** button beside it inverts the polarity of both input channels. The fixed output trim stays active when the clipper alone is off. The top-right power icon toggles the entire strip. Mint means active and amber means bypassed.
- High-pass and low-pass move independently. The number above each knob selects 6, 12, 18 or 24 dB/octave. Each Butterworth filter has a −3 dB corner. Dotted blue shows the combined cut response even if the filters occupy different positions.
- New instances have both EQs flat and the final hard clipper at 0 dBFS. The high-pass starts at 20 Hz and the low-pass at 22 kHz. Both filters, Gate, Drive, and Comp start off. Input and output trims start at unity. At low sample rates the actual filter corner is capped at 47% of the sample rate.
- Compare the **IN** and **OUT** needles for average level, then check the LED columns for sample peaks. Both meter pairs read after the respective trims. Positive output trim can exceed the clip threshold. This is a sample clipper, with no true-peak guarantee.

## Console EQ

Select **Console** on either EQ to edit its four bands directly on the curve. Click the **E** or **G** button to the left of **Graphic** to switch models. Each EQ has its own switch. Frequency, Q, Bell selections and gain knob positions stay put. Edits you make in G also apply when you switch back to E. Graphic keeps a separate set of controls.

**E Black** is the original Console EQ. **G Pink** has a black low band and a pink high band. Its shelves dip slightly before a boost and rise before a cut. Switch either outer band to Bell to work on the bass or treble without using a mid band.

The gain scales differ. For example, a low-band knob halfway from zero to full boost reads +7.5 dB in E and +9 dB in G. The readouts and graph follow the selected model.

| Band | Frequency | E gain | G gain | Shape |
| --- | --- | --- | --- | --- |
| Low | 30–450 Hz | ±15 dB | ±18 dB | Shelf or bell |
| Low mid | 200 Hz–2.5 kHz | ±15 dB | ±22 dB | Bell with variable Q |
| High mid | 600 Hz–7 kHz | ±15 dB | ±22 dB | Bell with variable Q |
| High | 1.5–16 kHz | ±15 dB | ±20 dB | Shelf or bell |

![Two independent four-band Console EQs on either side of Drive](Console.png)

The solid line shows the selected EQ. The dashed line shows the other active EQ, and the dotted line shows the separate filters. Hover over the graph to measure the selected EQ at a frequency.

![Inspecting a Console EQ response with the other EQ shown as a dashed curve](Response.png)

Drag a colored point horizontally for frequency and vertically for gain. The highlighted area shows the band's limits. Points follow the console markings, so they can sit away from the measured response. Select **LF**, **LMF**, **HMF** or **HF** to bring a point to the front and adjust its matching knobs above the graph.

- On either mid band, hold Ctrl during a drag to change Q. Drag up or scroll up on a point to narrow the bell. Release Ctrl to resume changing gain. The symbols beside each Q knob show narrow on the left and wide on the right.
- In either model, click **Bell** on a low or high band to toggle the shape. A lit button selects a bell. When the light is off, the band is a shelf. Ctrl+Alt-clicking the point also toggles Bell.
- Ctrl-scroll a point for gain. Hold Shift for precision. Hold Alt at any time during a drag to lock the next direction of movement. Release Alt to move freely again. Double-click a point to type frequency, then press Tab for gain and, where available, Q.
- Right-click or Alt-click a point, knob, or band label to reset that band’s gain to 0 dB. Its frequency, Q and Bell setting stay in place, and the point stays available for dragging. Use the EQ power button to bypass the whole stage.

**Graphic** and **Console** select the processing model. Each stage stores both sets of controls and uses only the selected one. Graphic restores the editable six-band EQ. Both EQs share the **Analyzer** setting. Select **In** or **Out** to see the spectrum behind the curves, or **Off** to pause analysis.

All four bands start at 0 dB. Turn a mid-band Q knob left for a narrower bell (up to Q 3) or right for a broader one (down to Q 0.5). Drag a knob or its value, hold Shift for fine changes, Ctrl-click to reset, or double-click to type. Tab advances through the numeric controls.

E approximates the Black EQ in bx_console SSL 4000 E. G is a hybrid. Its shelves and mid bands use measurements of the Pink EQ in bx_console SSL 4000 G. Its outer bells use measurements of bx_console SSL 9000 J mapped to the G frequency and gain scales. Below 40 Hz, the low bell extends the shape measured at 40 Hz. Treat the readouts as console markings. The measured peak frequency and gain can differ from the markings, and the curves change shape with gain. The models cover the EQ response only. They add no console noise, distortion or channel variation and run without bx_console.

At 48 kHz, a comparison of DundaStrip E and the Black EQ in bx_console SSL 4000 E across 200 single-band settings measured a 0.13 dB RMS difference in magnitude response, with a maximum sampled difference of 1.02 dB. The test compared low-level impulse responses against each plug-in's flat response at 162 log-spaced FFT bins per setting from approximately 20 Hz to 20 kHz. Filters, dynamics and added coloration were off.

## Graphic EQ

In **Graphic**, each EQ has six band slots. All twelve slots start disabled. Click anywhere on the graph to create the first point. Select any slot with its numbered button and use the adjacent power switch. The solid line shows the selected EQ. Its curve dims when bypassed so you can still edit it. The dashed line shows the other EQ only when that stage is active. The points show individual settings, so they can sit away from the total curve.

Click empty graph space to create a band. The click position picks its initial shape. You can change it in the band menu above the graph. Dragging across a boundary keeps the chosen shape.

| Click frequency | At or above 0 dB | Below 0 dB |
| --- | --- | --- |
| Below 100 Hz | Low shelf | High-pass |
| 100 Hz to 10 kHz | Bell | Bell |
| Above 10 kHz | High shelf | Low-pass |

Bells start at Q 1. Shelves and pass filters start at Q 0.707. Bells and shelves offer ±24 dB gain. For **High-pass** and **Low-pass**, click or scroll the slope field to choose 6, 12, 18 or 24 dB/octave. Ctrl-click resets the slope to 12 dB/octave. Each band has its own setting, independent of the separate filter modules.

At 12, 18 or 24 dB/octave, drag the point up or down to adjust resonance (Q 0.25–12). Q 0.707 gives a smooth Butterworth roll-off. Q 2 gives a 6 dB boost at the cutoff. At 6 dB/octave the filter has no resonance and the Q control is disabled. Switching back to a steeper slope restores Q. Switching back to a bell or shelf restores its stored gain.

| Gesture | Result |
| --- | --- |
| Drag the grip centered beneath the graph | Change the graph height in a resizable host. Double-click the grip to restore the tall default. The editor opens at 1208 × 814 and keeps the lower controls visible |
| Drag a point | Frequency horizontally, gain vertically. High-pass and low-pass use vertical movement for Q |
| Press or release Ctrl during a drag | On bells and shelves, hold Ctrl for vertical Q changes, release it for gain. Frequency remains horizontal and the mouse can stay down |
| Wheel on a point / Ctrl-wheel | Q / gain. Both adjust Q on high-pass and low-pass bands |
| Hold Shift | Fine adjustment |
| Hold Alt at any point during a drag | Lock to the next direction of movement. Release Alt to move freely again |
| Alt-click / Ctrl+Alt-click a point | Bypass the band / cycle through all five shapes |
| Right-click a point or use Delete | Disable that band. Its numbered slot retains the settings |
| Click or click-drag empty graph space | Use the first disabled slot. The initial click determines the shape |
| Double-click a point | Type frequency, then Tab through the available gain and Q fields |
| Drag a knob or a numeric readout vertically | Adjust its value |
| Ctrl-click a knob or numeric readout | Reset it to its default |
| Double-click or right-click a numeric control | Type a value, e.g. 2k for 2000 Hz. Enter applies, Esc cancels |

## Analyzer and metering

The **IN** and **OUT** needles in the header follow the average level. A steady sine wave peaking at −18 dBFS reads 0 VU. The meters average the absolute signal levels of the two channels, so opposite polarities cannot cancel. Each needle takes about 300 ms to reach 99% of a steady reading.

For level matching, loop a representative passage and adjust Output until both needles swing through a similar range. Check the result by ear with bypass. The VUs are a guide to average level, not a measurement of perceived loudness.

The **Ember** LEDs on the right show stereo sample peaks against one shared scale from −60 to +6 dBFS. Each segment spans 1 dB. A thin marker holds each channel's peak for 0.8 seconds. The red lights beside the corresponding needle and LED pair indicate a sample above 0 dBFS on either channel. In mono, both columns show the same channel and the VU calibration stays the same.

The compressor’s **GR** needle measures gain reduction in dB. It rests on the right at 0 and swings left toward 20 as compression increases.

**Analyzer** shows the stereo spectrum under the EQ curves. **In** reads the signal after input gain. **Out** reads the final output after trim and is selected when the editor opens. **Off** hides the spectrum and stops analysis. The display uses an 8192-sample Hann window and combines left and right power so opposite polarities remain visible. The blue fill spans −96 to 0 dBFS from bottom to top. The numbered vertical axis on the left refers to EQ gain.

The **Drive** and **Clip** lights show the strongest attenuation on either channel and hold peaks for 160 ms. Drive includes Mix and excludes automatic level matching, Trim, DC removal and the expanding half-cycle of Biased Tanh. Clip measures attenuation before output trim.

| Drive and Clip lights | Attenuation |
| --- | --- |
| Dark | Below 0.01 dB |
| Green | 0.01 to under 1 dB |
| Yellow | 1 to under 3 dB |
| Amber | 3 to under 6 dB |
| Red | 6 dB or more |

## Gate

Gate starts bypassed, just after the two filters. Drag its tile anywhere between Input and Clip. The detector reads the signal at that position. A peak on either channel opens both, and the light turns green as audio passes.

- **Thresh** sets the opening level from −90 to 0 dBFS. The closing threshold sits 3 dB lower to prevent chatter.
- **Hold** keeps the gate open for 0 to 500 ms after the detector falls below the closing threshold. Each return above that threshold restarts the timer. Try 0 ms for a tight cutoff or increase it to let a snare ring before release. Ctrl-click resets Hold to 25 ms.
- **Attack** sets the time to open 99% and **Release** sets the time to attenuate 60 dB after the hold. The defaults are 1 ms and 120 ms. The gate adds no latency.
- The two **Sidechain** knobs filter only the internal detector at 12 dB/octave. Drag **HP** up to reject rumble or **LP** down to reject cymbal bleed. Double-click to type a frequency in Hz. Ctrl-click either knob to switch that filter off. The endpoints of 20 Hz and 22 kHz represent Off.

## Compressor

Turn on the compressor with its power button, then choose **Clean** or **FET**. Each mode remembers its own settings. Both link the channels in stereo and work without lookahead.

- **Clean** combines a peak detector with a short average of signal power. Isolated hits recover faster than sustained notes. Set Threshold, Ratio, Attack, Release and Knee, then adjust Makeup from −12 to +24 dB. Set Ratio fully clockwise or type `inf` for ∞:1. Transients can still pass through. Use the output clipper for a strict sample ceiling.
- **FET** uses feedback compression. Drag or scroll the Ratio knob through **4:1**, **8:1**, **12:1**, **20:1** and **All**. Right-click or double-click to pick from the list. Ctrl-click resets to 4:1. Higher ratios also raise the threshold, so turn up Input until you see the desired reduction. **All** lets more of the initial hit through, adds stronger coloration and recovers quickly. Attack spans 20–4000 µs and Release spans 50–1100 ms. Turn either FET timing knob clockwise, drag up or scroll up for faster timing. The values show the actual time. This direction change preserves the timing in existing projects and automation.
- **Link FET Input and Output** by holding Alt while dragging either knob. Adding 3 dB to Input takes 3 dB off Output, for example. Release Alt to resume adjusting just one knob. Hold Shift for fine adjustment. Both controls stop if either reaches its limit. Compression can still change perceived loudness.
- **Parallel compression** works inside FET. Start at 100% Mix, match the wet level with Output, then lower Mix to bring the original signal back. The needle in both modes shows gain reduction before output trim and blending, from 0 dB on the right to 20 dB on the left.

![FET compressor with the Ratio knob set to All](FET.png)

## Processing

- **Tanh** uses a symmetric hyperbolic tangent. **Biased Tanh** shifts the input by 0.32, subtracts the resulting offset and normalizes the slope at zero. The asymmetry adds even harmonics. A 7 Hz DC servo removes residual bias.
- **Soft** and **Hard** use PeakShifter's quadratic knee and hard ceiling. Drive is gain compensated. In either clipping mode, +12 dB Drive corresponds to a −12 dB threshold before level matching, Mix and Trim. Mix blends the delayed dry and processed paths. Trim applies to the blend.
- In **Oversampling**, choose **Live** (default Off) and **Render** (default 4×) independently. Drive and Clip use the selected rate. Off keeps FET at 1×. Selecting 2×, 4× or 8× runs FET saturation at 2× to reduce aliasing without changing the detector or gain-reduction timing. Clean always runs at the host rate.
- Render applies when the VST3 host signals offline processing. Real-time bounces can use Live. Match the settings to hear the same processing in both modes. Existing projects using FET with oversampling enabled can sound different, especially in All mode. Set both menus to Off for the original 1× signal path.
- Normal mode adds 40 samples, about 0.83 ms at 48 kHz, including Off and bypass. With Drive, FET and Clip all processing audio at once, oversampling uses slightly shorter Drive and Clip filters to keep the same delay. Continuous edits are smoothed and changes to routing crossfade.
- Enable **Zero Latency** in the header for tracking. Drive, FET and Clip run at 1× in playback and export, and the strip adds zero samples of delay, even in bypass. Turn it off to restore your Live and Render choices. The switch is saved per instance and stays out of automation. Switch while stopped to avoid a possible interruption as the host updates delay compensation.
- Mono and stereo, 32-bit and 64-bit sample buffers are supported. The host saves routing and effect parameters. The editor is resizable in hosts supporting VST3 resizing.

## Updating

Version 0.15.2 updates the distribution under the GNU Affero General Public License v3. The download includes the license, third-party notices and build instructions. Audio processing, controls, routing, latency, parameter IDs, automation and saved sessions are unchanged from v0.15.1. Existing projects need no adjustments.

Version 0.15.1 reduces CPU use for oversampled Drive and for the output clipper when its input stays safely below clipping. At 0% Mix, Drive skips unused work while keeping the history needed when you bring the wet signal back. Audio, routing, latency, saved settings and automation are unchanged from v0.15.0. Existing sessions need no adjustments.

Version 0.15.0 opens Console EQ directly on the curve. The separate knob view and view switch are gone. Select a band to use its colored controls above the graph. Drive emphasis and Gate sidechain now use compact knobs with permanent readouts. The IN and OUT VU scales read 0, 1, 2, 3 at the red end. Meter calibration, audio processing, saved settings and automation are unchanged from v0.14.1.

Version 0.14.1 renames Line to **Tanh** and Tube to **Biased Tanh**. The curves, mode order, saved settings and automation values are unchanged.

Version 0.14.0 adds Cubic between Tube and Soft in the Drive menu. Older saved settings recall the same modes as in v0.13.0. Check Drive character automation separately, especially in sessions from the six-mode era. Keep a copy of older sessions before saving in v0.14.0. Earlier versions cannot read the new state format.

Version 0.13.0 adds dedicated 2× FET saturation whenever Live or Render oversampling is active. Existing sessions keep their settings. Check offline exports if you use different Live and Render rates. Zero Latency and Off preserve the original FET sound.

Version 0.12.0 simplifies Drive to Line, Tube, Soft and Hard. Saved Tape settings open as Line and Color Tube settings open as Tube. The other Drive controls keep their values. These substitutions can change the sound. Check Drive character automation after updating because hosts can rescale the shorter menu. Keep a copy of your projects and [v0.11.1](https://github.com/raphael-foliveira/DundaStrip/releases/tag/v0.11.1) for exact recall of the removed modes.

Version 0.10.2 smooths the G high shelf around ±16 dB. Existing projects and automation retain their settings. The sound changes only when the G high shelf has more than 15 and less than 17 dB of boost or cut. The high Bell mode and all other bands are unchanged.

Version 0.10.1 adds the G model and a shared E/G switch on each Console EQ. Earlier public releases recall on E with existing automation IDs. Save a copy before updating if you may need to roll back. Earlier versions cannot load the new state format.

Version 0.9.0 adds twin VUs, paired stereo peak meters, colored Console EQ caps, graphite knobs and smoked amber mode buttons. The plug-in ID, parameter mapping and saved state format carry over from 0.8.2.

Version 0.8.1 combines tracking and mixing in **DundaStrip**. Projects using the original DundaStrip open with Zero Latency off. If you used the separate **DundaStrip Zero Latency** entry from v0.8.0, keep a copy of that version to reopen those sessions. It used a different plug-in ID. Back up your projects before saving with 0.8.1 because earlier builds cannot read the new state format.

Version 0.7.3 added FET compression and retuned Clean.

Projects from 0.6.4 open in Clean with their saved settings. Check the compressor timing and Drive trim by ear. Save a separate copy if you need to roll back. Version 0.6.4 cannot read states saved by 0.7.3.

Version 0.6.4 opens with both EQs visible. Projects from 0.5.0 and earlier retain their settings and open in Graphic mode. Save a separate project copy if you may need to roll back. Version 0.5.0 cannot read states saved by 0.6.x.

The 0.6.0–0.6.3 preview builds use the same preset format. Previously bypassed Console bands load at 0 dB. Check sessions that automated those individual switches, as the old band bypass automation is ignored.

Version 0.5.0 preserves the saved dB value of Drive emphasis from 0.4.0 and the existing bell and shelf shape values. Check any DAW automation of emphasis gain. Normalized envelopes now cover ±24 dB, so a point that previously gave +9 dB can give +12 dB. Save a copy of your session before updating, as earlier versions cannot load the new state format.

**Moving from FlowStrip** — DundaStrip uses the same VST3 class IDs as the earlier FlowStrip builds. Close the DAW and move the old `FlowStrip.vst3` folder outside all scan paths before installing DundaStrip. Keep the old build and a backup of your session until you have checked recall in your host.

Version 0.4.0 starts older presets with neutral Drive emphasis. When loading a project that used inverse band links, the saved settings of each linked EQ A band are copied into EQ B with opposite gain. Both EQs are then independent. Old link automation is ignored. Check any automation that relied on EQ B following EQ A, including previously inactive automation on EQ B. Back up your project before saving as older versions cannot read the new preset format.

Projects from 0.3.0 keep their original 25 ms gate hold. Projects from 0.2.3 and earlier open with Gate and input polarity inversion off.

The original Signal flow parameter still orders the original six stages. Gate position selects one of seven insertion points. Automate both parameters when moving other stages across the gate.

The state loader preserves the filter frequencies and finite compressor ratios saved in earlier builds, including 20:1. Check existing host automation in the top 5% of the Ratio knob's travel. That part now covers the extended ratio range, ending at ∞:1.

The original DundaStrip plug-in ID stays the same. Older 0.1 and 0.2.0 plug-in states retain their original 2× oversampling on both paths. New instances use Off and 4×. The 0.1 state loader converts old EQ gains to the new range without changing their dB values and sets compressor makeup to unity. Check any DAW-written EQ gain automation from 0.1 separately. Previously recorded normalized automation may span the wider range. Keep copies of older projects before saving with a new version.

## Installation

Download the [Windows x64 ZIP](https://github.com/raphael-foliveira/DundaStrip/releases/download/v0.15.2/DundaStrip-0.15.2-Windows-x64.zip), close your DAW and extract the ZIP. If updating, back up the existing DundaStrip.vst3 folder outside all plug-in scan paths. Copy the complete **DundaStrip.vst3** folder into `C:\Program Files\Common Files\VST3` and start REAPER. In the FX browser search for **DundaStrip** under **VST3**. If needed, use Preferences → Plug-ins → VST → Re-scan for new or modified plug-ins. To uninstall, close the DAW and remove only the DundaStrip.vst3 folder. PeakShifter has different VST3 IDs and is unaffected.

## Rebuild and verify

Download the [v0.15.2 corresponding source ZIP](https://github.com/raphael-foliveira/DundaStrip/releases/download/v0.15.2/DundaStrip-0.15.2-Corresponding-Source.zip) and extract it to a short writable path. It contains the DundaStrip source and the required parts of the Steinberg VST 3 SDK 3.8.0 build 66. Keep the `DundaStrip` and `vst3sdk` folders side by side. See [third-party notices](THIRD-PARTY-NOTICES.txt) for the pinned revisions and licenses.

Use CMake 3.25 or newer, Visual Studio 2022 with Desktop development with C++ and the Windows SDK. In PowerShell, from the extracted `DundaStrip` directory, run

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 -DBUILD_TESTING=ON
cmake --build build --config Release --target DundaStrip DspTests EditorTests --parallel 4
ctest --test-dir build -C Release --output-on-failure
```

If building from a Git checkout, clone the SDK alongside this repository with `git clone --recursive --branch v3.8.0_build_66 https://github.com/steinbergmedia/vst3sdk.git ../vst3sdk` or point CMake at an existing SDK with `-DVST3_SDK_PATH="C:/path/to/vst3sdk"`.

The output bundle is `build/VST3/Release/DundaStrip.vst3`. The SDK validator runs on the plug-in build. SignalPath tests the DSP and routing, including zero-latency impulses and live/offline equivalence. Editor opens the plug-in in a hidden Windows host and checks latency notifications, sample alignment, state recall and automation timing. You can also use the Ninja generator in a Visual Studio x64 developer shell with `-DCMAKE_BUILD_TYPE=Release` instead of the Visual Studio generator and architecture arguments.

The VST3 wrapper, Windows editor infrastructure, biquad math, clipping curves and oversampling design draw on [DundasDSP PeakShifter](https://github.com/raphael-foliveira/PeakShifter). The SDK license accompanies the binary in Contents/Resources.

## License

DundaStrip is distributed under the [GNU Affero General Public License v3](LICENSE) without warranty. The [corresponding source](https://github.com/raphael-foliveira/DundaStrip/releases/download/v0.15.2/DundaStrip-0.15.2-Corresponding-Source.zip) includes the build files and SDK inputs for the Windows release.
