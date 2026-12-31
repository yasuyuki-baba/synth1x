# Public verification map

Use this index to find the automated check for a product change. The
[test guide](../../tests/README.md) gives build commands, focused runs and
sanitizer options. The [manual platform guide](manual-platform.md) covers GUI
interaction, DAW sessions and physical devices.

## Loading, state and editor

| Area | Representative tests | What they verify |
| --- | --- | --- |
| Patch import and export | [PatchFormat](../../tests/PatchFormatTest.cpp), [PatchImportWorkspace](../../tests/PatchImportWorkspaceTest.cpp), [LoadingBehavior](../../tests/LoadingBehaviorTest.cpp) | Version conversion, XML and text round trips, title changes that preserve the source format, source metadata, fractional dials and rejected input. Accepted file versions and independently observed native versions are listed in the [loading contract](../contracts/patch-loading.md). |
| Banks and library | [PatchLibrary](../../tests/PatchLibraryTest.cpp), [ArchiveBank](../../tests/ArchiveBankTest.cpp), [BankBoundary](../../tests/BankBoundaryTest.cpp), [PresetFiles](../../tests/PresetFilesTest.cpp), [PatchCatalog](../../tests/PatchCatalogTest.cpp), [tag reports](../../tests/test_tag_reports.py) | Batch imports, temporary copies and shared library recall, shared conflict decisions, archive limits, whole-bank recovery, skipped registration counts and incremental recovery from oversized libraries, saving and refreshing, mixed-format archives, metadata transfer and rollback on rename or conversion, snapshot export and overwrite protection, source identity, shared caches, filters, cross-instance tag overrides and Program Change slots. Tag tests exercise authored examples. |
| [Linked sounds](../gui/patch-library.md#add-from-url) | [LibraryUrl](../../tests/LibraryUrlTest.cpp) | Direct HTTPS link validation, compound patch suffixes on numbered copies, download limits, staging, persistent links, conditional refresh, validator-only responses, quota rechecks between downloads, transfer of links after a verified folder move, preservation of cached bytes and links at capacity, recovery after failed downloads, local edit protection and unlinking. |
| Host parameters and session state | [ProcessorBridge](../../tests/ProcessorBridgeTest.cpp), [ProcessorContracts](../../tests/ProcessorContractsTest.cpp), [ProcessorState](../../tests/ProcessorStateTest.cpp), [StateRepresentation](../../tests/StateRepresentationTest.cpp), [PatchComparison](../../tests/PatchComparisonTest.cpp) | AUv3 late Note Off timing, parameter definitions, numeric parsing, transactional recall, disabled MIDI destinations in both A/B slots and sound ownership. |
| Editor presentation and input | [EditorLayout](../../tests/EditorLayoutTest.cpp), [EditorInteraction](../../tests/EditorInteractionTest.cpp), [EditorKeyboard](../../tests/EditorKeyboardTest.cpp), [EditorPalette](../../tests/EditorPaletteTest.cpp) | Layout bounds, mobile page geometry and preset paths, library column hit tests, effect and LFO destination labels, control binding, neutral MIDI Sensitivity reset, keyboard mapping, lost touch capture, quick retaps and palette edit/import/apply behavior. Native drawing, focus and dialogs require a running editor. |

## DSP and receiver coverage

| Area | Representative tests | What they verify |
| --- | --- | --- |
| Render controls and basic DSP | [RenderPolicy](../../tests/RenderPolicyTest.cpp), [DspBasics](../../tests/DspBasicsTest.cpp) | Control mapping, idle reset, oscillator pitch, drive stability and bitwise comparisons of Unison mixing and oversampled chord filters against scalar rendering. |
| MIDI, voices and ARP | [PerformanceBehavior](../../tests/PerformanceBehaviorTest.cpp), [HostLifecycle](../../tests/HostLifecycleTest.cpp), [ArpeggiatorBehavior](../../tests/ArpeggiatorBehaviorTest.cpp), [GeneratedInput](../../tests/GeneratedInputTest.cpp) | Event order, routed Pan depth, fractional levels at neutral modulation, live CC1/CC2 ARP Gate timing, simultaneous Unison slot reuse, ordered ARP startup on an empty keyboard, ARP gain at varying callback sizes, pedal, release and buffer bounds. |
| Shared modulation and history | [ModulationBehavior](../../tests/ModulationBehaviorTest.cpp), [LfoPhasePrecision](../../tests/LfoPhasePrecisionTest.cpp), [HistoryQueueBehavior](../../tests/HistoryQueueBehaviorTest.cpp) | Clock and random-source ownership, phase progression, receiver ordering and queue overflow/reuse. |
| Oscillators and render precision | [OscillatorRead](../../tests/OscillatorReadTest.cpp), [FmPhaseCorrection](../../tests/FmPhaseCorrectionTest.cpp), [PwmPrecision](../../tests/PwmPrecisionTest.cpp), [Oversampling](../../tests/OversamplingTest.cpp), [BoundedPrecision](../../tests/BoundedPrecisionTest.cpp) | Phase, bitwise fixed-span comparisons against scalar rendering with Stack and Sub toggles, interpolation, FM/Sync/Ring, fine-frame tonal Sync crossings, quality switches, latency, bitwise comparisons of paired upsampling against consecutive frames and stereo FIR against independent channels for both final stages, FIR tails and folded sideband or harmonic checks on generated signals. |
| Envelopes and filters | [ContinuousLevel](../../tests/ContinuousLevelTest.cpp), [FilterEnvelopePrecision](../../tests/FilterEnvelopePrecisionTest.cpp), [FilterPath](../../tests/FilterPathTest.cpp), [FilterBehavior](../../tests/FilterBehaviorTest.cpp) | Fractional edits, envelope continuity, coefficient changes and retained kernel state. |
| Output and effects | [OutputTonePrecision](../../tests/OutputTonePrecisionTest.cpp), [OutputPipelinePath](../../tests/OutputPipelinePathTest.cpp), [EqualizerBehavior](../../tests/EqualizerBehaviorTest.cpp), [EffectLifecycle](../../tests/EffectLifecycleTest.cpp), [EffectsBehavior](../../tests/EffectsBehaviorTest.cpp), [DelayPath](../../tests/DelayPathTest.cpp), [ChorusPath](../../tests/ChorusPathTest.cpp) | Stage order, stereo routing, pan slew across sample rates, tails, reset, wet clock gating through quiet Attack and full sine attenuation, delay timing, overdrive stability and stereo history, digital distortion fold boundaries, phaser stage and routing changes, and chorus interpolation up to 384 kHz. |
| Instance and callback behavior | [PlaybackBehavior](../../tests/PlaybackBehaviorTest.cpp), [RealtimeBehavior](../../tests/RealtimeBehaviorTest.cpp) | Separate-instance isolation, prepared callback heap activity and allocation-failure ownership. Heap instrumentation covers C++ allocation and, on Linux, wrapped C heap calls. Timing and device underruns require separate measurement. |

Generated inputs exercise particular signal paths and event histories. For a
claim about original-engine compatibility or preservation across a refactor,
use the [validation contract](../contracts/validation.md) and the
[reference comparison procedure](reference-comparisons.md).

## Build, tools and native formats

| Area | Checks | Scope |
| --- | --- | --- |
| Build and packaging | [Naming](../../tests/test_lint_naming.py), [version](../../tests/test_build_version.py), [packages](../../tests/test_build_tools.py) | Naming rules, build identity, platform artifacts, embedded libarchive terms and platform-specific notices in archives and staged disk images. |
| Measurement tools | [WAV input](../../tests/test_measurement_common.py), [comparison](../../tests/test_compare_waves.py), [gain](../../tests/test_gain_regression.py), [diagnostics](../../tests/test_render_diagnostics.py) | Channel order, raw errors, gain and diagnostic reports. |
| Linux SDK parameters | [ParameterSetup](../../tests/sdk/ParameterSetupTest.cpp) | Stepping, ranges and display text with the pinned iPlug2 parameter implementation. |
| VST3 and CLAP format validation | [pluginval and clap-validator in native CI](../ci.md#build-checks) | Scanning, plugin lifecycle and format-level processing checks against native build outputs on Linux, Windows and macOS. |
| Native VST3 host API | [PatchNotificationTest](../../tests/sdk/vst3/PatchNotificationTest.cpp) | Windows/Linux headless checks of parameter publication, host echo, MIDI offsets, Program Change and A/B recall. |
| AUv3 distribution | [Release checks](../../tests/test_auv3_release.py), [signed Mac test](../apple-store.md) | Check iOS app and extension audio permissions and the macOS extension folder entitlements. Compare bundled notices in [Apple builds](../../tools/build_auv3.sh). Verify external library access and links after a folder move on a signed Mac build. |
| AUv3 editor and MIDI | [Simulator checks](../apple-auv3.md#check-the-editor-on-github-actions) | On the self-hosted Mac, check iPad and iPhone device families, App Group access, AU state recall, all three tabs and window coverage in both orientations, and a Files import, load, export and reimport. Exercise an initial start failure and retry, then audio recovery after simulated configuration changes, route changes and interruptions. Check the on-screen key highlight and measure stereo output before, during and after a note from both touch input and host MIDI. |
| Built-plugin audio | [Native smoke tests](../../tests/native/README.md) | Loads actual VST3/CLAP modules and macOS AUv2 through host APIs. Checks sound, silence and state restore without a DAW or audio device. |
| AU editor lifetime | [AuEditorSmoke](../../tests/native/AuEditorSmoke.mm) | Opens the built AU Cocoa view repeatedly, including requests before the old view is explicitly detached. Requires a macOS graphical session; does not certify DAW behavior. |
| macOS editor alignment | [EditorAlignmentSmoke](../../tests/native/EditorAlignmentSmoke.mm) | Checks top alignment with flipped and unflipped Cocoa parents, changing heights and nonzero bounds origins. Does not exercise host resize negotiation. |

Record the platform and configuration when reporting a native or sanitizer run.
