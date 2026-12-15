# DundaStrip

**A reorderable channel strip by DundasDSP for Windows x64 VST3 hosts.**

[Download the Windows VST3](https://github.com/raphael-foliveira/DundaStrip/releases/latest) · [Installation](#installation) · [Controls](#graph-and-controls) · [Build from source](#rebuild-and-verify)

Drag the high-pass filter, low-pass filter, gate, two six-band EQs, Drive, and compressor into any of 5,040 orders. Input gain stays first and the output clipper stays last. EQ A and EQ B are independent. Drive has its own matched high shelves for frequency-selective saturation.

![Independent EQ curves with Drive emphasis, gate and compressor enabled](Example.png)

## First listen

On a drum loop, leave both EQs flat and switch on **Drive**. Choose **Soft** in the Drive header and start with 9 dB of drive. Leave the emphasis frequency at 3.50 kHz and drag the gain beside **Emph** up to +6 dB. Click **Emph** to compare the attack of the snare and cymbals with and without the shelves. Try negative gain to soften the top end going into the shaper.

## Drive emphasis

The two fields at the bottom of Drive set the high shelf frequency (100 Hz to 16 kHz) and gain (±24 dB). Both accept dragging, mouse wheel, Shift for fine adjustments, double-click to type and Ctrl-click to reset. **Emph** toggles both shelves together and retains your values. New instances start at 0 dB and 3.50 kHz.

Positive emphasis pushes bright sounds into saturation earlier. All frequencies share the same shaper, so a strong cymbal hit can also reduce the bass underneath it. For extreme settings, start with Drive low and bring it up while listening to the full mix.

A +6 dB shelf before saturation gets a matching −6 dB shelf afterwards, with the same frequency and a fixed Q of 0.707. The shelves run at the selected internal sample rate for all four modes and travel with Drive. The frequency is capped at 45% of the host sample rate. The inverse shelf acts on the difference the shaper creates, preserving the dry path. This cancels the linear EQ change while leaving the effect of saturation audible. Drive Mix and Trim follow the shelf pair.

Use EQ A and EQ B for broader tone shaping. For example, cut a boxy resonance before Drive and adjust the brightness independently afterwards. Moving either EQ anywhere in the chain leaves the emphasis pair intact.

## Signal flow

- Drag any middle tile to another position. Release to apply the preview. The small power icons bypass individual stages. Clicking an EQ tile also opens its graph.
- Input gain and the final clipper keep their positions. The knob in the Input tile spans ±24 dB. The **Ø** button beside it inverts the polarity of both input channels. The fixed output trim stays active when the clipper alone is off. The top-right power icon toggles the entire strip. Mint means active and amber means bypassed.
- High-pass and low-pass move independently. The number above each knob selects 6, 12, 18 or 24 dB/octave. Each Butterworth filter has a −3 dB corner. Dotted blue shows the combined cut response even if the filters occupy different positions.
- New instances have both EQs flat and the final hard clipper at 0 dBFS. The high-pass starts at 20 Hz and the low-pass at 22 kHz. Both filters, Gate, Drive, and Comp start off. Input and output trims start at unity. At low sample rates the actual filter corner is capped at 47% of the sample rate.
- IN and OUT show sample peaks in dBFS after the respective trims. The compressor GR meter shows attenuation in dB. Positive output trim can exceed the clip threshold. This is a sample clipper, with no true-peak guarantee.

## Graph and controls

Each EQ has six band slots. All twelve slots start disabled. Click anywhere on the graph to create the first point. Select any slot with its numbered button and use the adjacent power switch. The solid line shows the selected EQ. Its curve dims when bypassed so you can still edit it. The dashed line shows the other EQ only when that stage is active. The points show individual settings, so they can sit away from the total curve.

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
| Drag the grip centered beneath the graph | Change the graph height in a resizable host. Double-click the grip to restore the tall default. The editor opens at 1080 × 814 and keeps the lower controls visible |
| Drag a point | Frequency horizontally, gain vertically. High-pass and low-pass use vertical movement for Q |
| Press or release Ctrl during a drag | On bells and shelves, hold Ctrl for vertical Q changes, release it for gain. Frequency remains horizontal and the mouse can stay down |
| Wheel on a point / Ctrl-wheel | Q / gain. Both adjust Q on high-pass and low-pass bands |
| Hold Shift | Fine adjustment |
| Hold Alt while starting a point drag | Lock to the first axis moved |
| Alt-click / Ctrl+Alt-click a point | Bypass the band / cycle through all five shapes |
| Right-click a point or use Delete | Disable that band. Its numbered slot retains the settings |
| Click or click-drag empty graph space | Use the first disabled slot. The initial click determines the shape |
| Double-click a point | Type frequency, then Tab through the available gain and Q fields |
| Drag a knob or a numeric readout vertically | Adjust its value |
| Ctrl-click a knob or numeric readout | Reset it to its default |
| Double-click or right-click a numeric control | Type a value, e.g. 2k for 2000 Hz. Enter applies, Esc cancels |

## Analyzer and metering

**IN** and **OUT** share a scale from −60 to +6 dBFS. Each segment spans 3 dB. A thin marker holds each peak for 0.8 seconds, and the bar turns red when the held peak exceeds 0 dBFS. The compressor’s **GR** scale runs from 0 to 18 dB of reduction, with one segment per dB and labels every 3 dB.

**Analyzer** shows the stereo spectrum under the EQ curves. **In** reads the signal after input gain. **Out** reads the final output after trim and is selected when the editor opens. **Off** hides the spectrum and stops analysis. The display uses an 8192-sample Hann window and combines left and right power so opposite polarities remain visible. The blue fill spans −96 to 0 dBFS from bottom to top. The numbered vertical axis on the left refers to EQ gain.

The **Drive** and **Clip** lights show the strongest attenuation on either channel and hold peaks for 160 ms. Drive includes Mix and excludes Trim, DC removal and the expanding half-cycle of Tube. Clip measures attenuation before output trim.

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
- The two **SC** fields filter only the internal detector at 12 dB/octave. Drag **HP** up to reject rumble or **LP** down to reject cymbal bleed. Double-click to type a frequency in Hz. Ctrl-click each field to switch it off. The endpoints of 20 Hz and 22 kHz represent Off.

## Processing

- **Line** has a symmetric, rounded overload curve. **Tube** uses an asymmetric curve that generates even harmonics, with a DC servo. These are original transfer functions inspired by line and tube stages. Neither models a specific hardware unit.
- **Soft** and **Hard** use PeakShifter's quadratic knee and hard ceiling. Drive is gain compensated. In either clipping mode, +12 dB Drive corresponds to a −12 dB threshold before Mix and Trim. Mix blends the delayed dry and processed paths. Trim applies to the blend.
- **Comp** uses a stereo-linked feed-forward peak detector, a variable soft knee and exponential attack and release on gain reduction in dB. The manual **Makeup** knob spans −12 to +24 dB after compression. It starts at 0 dB and follows the compressor when moved or bypassed. GR reports reduction before makeup.
- For **∞:1**, turn Ratio fully clockwise or double-click and type `inf`. With the knee at zero and makeup at unity, sustained peaks above threshold settle at the threshold. Attack and release still work. There is no lookahead, so fast transients can pass. Use the output clipper if you need a strict sample ceiling.
- The two **Oversampling** menus in the header control both Drive and Clip. Select Off, 2×, 4× or 8× independently for **Live** (default Off) and **Render** (default 4×). Render applies when the VST3 host signals offline processing. Real-time bounces can use Live. Match the settings to hear the same processing in both modes. Total plug-in latency is fixed at 40 samples, about 0.83 ms at 48 kHz, including Off and bypass. Continuous edits are smoothed and changes to routing crossfade.
- Mono and stereo, 32-bit and 64-bit sample buffers are supported. The host saves routing and effect parameters. The editor is resizable in hosts supporting VST3 resizing.

## Updating

Version 0.5.0 preserves the saved dB value of Drive emphasis from 0.4.0 and the existing bell and shelf shape values. Check any DAW automation of emphasis gain. Normalized envelopes now cover ±24 dB, so a point that previously gave +9 dB can give +12 dB. Save a copy of your session before updating, as earlier versions cannot load the new state format.

**Moving from FlowStrip** — DundaStrip uses the same VST3 class IDs as the earlier FlowStrip builds. Close the DAW and move the old `FlowStrip.vst3` folder outside all scan paths before installing DundaStrip. Keep the old build and a backup of your session until you have checked recall in your host.

Version 0.4.0 starts older presets with neutral Drive emphasis. When loading a project that used inverse band links, the saved settings of each linked EQ A band are copied into EQ B with opposite gain. Both EQs are then independent. Old link automation is ignored. Check any automation that relied on EQ B following EQ A, including previously inactive automation on EQ B. Back up your project before saving as older versions cannot read the new preset format.

Projects from 0.3.0 keep their original 25 ms gate hold. Projects from 0.2.3 and earlier open with Gate and input polarity inversion off.

The original Signal flow parameter still orders the original six stages. Gate position selects one of seven insertion points. Automate both parameters when moving other stages across the gate.

The state loader preserves the filter frequencies and finite compressor ratios saved in earlier builds, including 20:1. Check existing host automation in the top 5% of the Ratio knob's travel. That part now covers the extended ratio range, ending at ∞:1.

The plug-in IDs stay the same. Older 0.1 and 0.2.0 plug-in states retain their original 2× oversampling on both paths. New instances use Off and 4×. The 0.1 state loader converts old EQ gains to the new range without changing their dB values and sets compressor makeup to unity. Check any DAW-written EQ gain automation from 0.1 separately. Previously recorded normalized automation may span the wider range. Keep copies of older projects before saving with a new version.

## Installation

Download the Windows x64 ZIP from [Releases](https://github.com/raphael-foliveira/DundaStrip/releases/latest), close your DAW and extract the ZIP. Copy the complete **DundaStrip.vst3** folder into `C:\Program Files\Common Files\VST3` and start REAPER. In the FX browser search for **DundaStrip** under **VST3**. If needed, use Preferences → Plug-ins → VST → Re-scan for new or modified plug-ins. To uninstall, close the DAW and remove only the DundaStrip.vst3 folder. PeakShifter has different VST3 IDs and is unaffected.

## Rebuild and verify

Use CMake 3.25 or newer, Visual Studio 2022 with Desktop development with C++, and the Steinberg VST3 SDK 3.8.0 with submodules. From this directory in PowerShell run

```powershell
git clone --recursive --branch v3.8.0_build_66 https://github.com/steinbergmedia/vst3sdk.git vst3sdk
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 -DVST3_SDK_PATH="$PWD/vst3sdk"
cmake --build build --config Release --target DundaStrip DspTests EditorTests --parallel 4
ctest --test-dir build -C Release --output-on-failure
```

The output bundle is `build/VST3/Release/DundaStrip.vst3`. The SDK validator runs on the plug-in build. SignalPath tests the DSP and routing. Editor loads the binary in a hidden Windows host and exercises the editor. You can also use the Ninja generator in a Visual Studio x64 developer shell with `-DCMAKE_BUILD_TYPE=Release` instead of the Visual Studio generator and architecture arguments.

The VST3 wrapper, Windows editor infrastructure, biquad math, clipping curves and oversampling design draw on [DundasDSP PeakShifter](https://github.com/raphael-foliveira/PeakShifter). The graph gestures were informed by [FabFilter's Pro-Q workflow guide](https://prod.fabfilter.com/help/pro-q/using/eqdisplay). The SDK license accompanies the binary in Contents/Resources.
