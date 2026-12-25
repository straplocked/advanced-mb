# DSP Documentation

This document describes the digital signal processing algorithms used in Advanced MB.

## Crossover Filter Design

### Algorithm: Linkwitz-Riley via Cascaded Cytomic TPT SVF

The crossover filters are Linkwitz-Riley types, constructed by cascading Cytomic TPT (Topology-Preserving Transform) State Variable Filter sections. This design was chosen for several reasons:

1. **Flat magnitude sum.** Linkwitz-Riley crossovers sum to unity at all frequencies, meaning the combined lowpass and highpass outputs reconstruct the original signal without colouration (when no per-band processing is applied).
2. **Zipper-free modulation.** The TPT SVF structure allows frequency and Q to be changed at sample rate without transient artifacts or instability.
3. **Unconditional stability.** The topology-preserving bilinear transform guarantees stability for any parameter value.

The core SVF filter is implemented in `SVFFilter` and is based on Andy Simper's technical papers (https://cytomic.com/technical-papers/). Each SVF section maintains two integrator states (`ic1eq`, `ic2eq`) and uses the key coefficient:

```
g = tan(pi * freq / sampleRate)
```

The per-sample tick equations are:

```
v3 = input - ic2eq
v1 = a1 * ic1eq + a2 * v3
v2 = ic2eq + a2 * ic1eq + a3 * v3
ic1eq = 2 * v1 - ic1eq
ic2eq = 2 * v2 - ic2eq
output = m0 * input + m1 * v1 + m2 * v2
```

The mix coefficients `m0`, `m1`, `m2` select the filter type (lowpass, highpass, bandpass, etc.) without changing the core algorithm.

### Crossover Slopes

`LinkwitzRileyFilter` builds each slope from a Butterworth prototype of order N
and runs it once (6 and 18 dB/oct) or twice (Linkwitz-Riley, BW_N squared). The
high-pass polarity is folded in so that **lp + hp is always an exact allpass**:

| Slope Index | Slope      | Prototype sections (per pass)      | Passes | HP polarity | lp + hp equals          |
|-------------|------------|------------------------------------|--------|-------------|--------------------------|
| 0           | 6 dB/oct   | 1st order                          | 1      | +           | input (no phase shift)   |
| 1           | 12 dB/oct  | 1st order (LR2 = BW1^2)            | 2      | inverted    | 1st-order allpass        |
| 2           | 18 dB/oct  | 1st order + 2nd order Q=1.0 (BW3)  | 1      | +           | 2nd-order allpass (Q=1)  |
| 3           | 24 dB/oct  | 2nd order Q=0.7071 (LR4)           | 2      | +           | 2nd-order allpass        |
| 4           | 36 dB/oct  | 1st + 2nd order Q=1.0 (LR6)        | 2      | inverted    | 1st x 2nd-order allpass  |
| 5           | 48 dB/oct  | 2nd order Q=0.5412 and Q=1.3066 (LR8) | 2   | +           | two 2nd-order allpasses  |

LR bands are -6 dB at the crossover frequency; the 6 and 18 dB/oct Butterworth
pairs are -3 dB. Because the TPT/bilinear mapping is applied identically to both
branches the identities hold exactly in the digital domain.

Frequency changes only recompute coefficients (no allocation, no state reset),
so crossover handles can be dragged or modulated without clicks.

### Band Splitting

`CrossoverFilterBank` splits the input into up to 13 regions (6 user bands plus
the gaps between them) with a cascade: crossover k splits the remainder into
band k (LP) and the new remainder (HP). On its own that cascade does not sum
flat once there are three or more regions, because band k is missing the phase
shift of every crossover above it. Each band b is therefore passed through the
allpass of crossovers b+1 .. N-2 (`LinkwitzRileyFilter::processAllpass`), so

```
sum(bands) = AP_0 * AP_1 * ... * AP_(N-2) * input
```

i.e. with no processing the plugin is magnitude-flat (tested to < 0.01 dB for
every slope and 2..13 regions, see `tests/CrossoverTests.cpp`).

When bands are added or removed, `configure()` keeps the state of crossovers
whose frequency did not change and primes new filters to the running signal,
and `MultibandEngine` crossfades from the old topology to the new one over
30 ms (the outgoing path reuses the per-band gain curves), so editing the band
layout during playback does not click.

The dry signal used by the Mix control is the unprocessed sum of the bands
(the same allpass as the wet path), so Mix < 100% never comb-filters.

## Gain Computer

The `GainComputer` class implements the static transfer function that maps input level (dB) to gain change (dB). It supports two modes: **compression** and **expansion**. The sign of **Range** selects the direction and its magnitude caps the gain change:

| Mode     | Range < 0 (downward, default)                | Range > 0 (upward)                            |
|----------|----------------------------------------------|-----------------------------------------------|
| Compress | downward compression above threshold         | upward compression (boost) below threshold    |
| Expand   | downward expansion below threshold           | upward expansion (boost) above threshold      |

This matches Pro-MB: the sign is the direction. Range = 0 turns the band's dynamics off. States saved before Dec 2026 (when positive meant downward) are migrated to negative values on load (`StateMigration.h`).

Auto gain only applies to downward compression.

### Downward Compression (Soft-Knee)

The soft-knee formula uses a quadratic transition region around the threshold:

```
Given: inputDB, threshold, ratio, kneeWidth, range

halfKnee = kneeWidth / 2

if inputDB <= threshold - halfKnee:
    gainReduction = 0                           (below knee: no compression)

else if inputDB >= threshold + halfKnee:
    excess = inputDB - threshold
    gainReduction = excess * (1 - 1/ratio)      (above knee: full compression)

else:
    x = inputDB - threshold + halfKnee
    gainReduction = (1 - 1/ratio) * x^2 / (2 * kneeWidth)   (in knee: quadratic)

gainReduction = min(gainReduction, range)       (clamp to range)
output = -gainReduction                         (negative = gain reduction)
```

When `kneeWidth = 0`, this reduces to a hard-knee compressor. The `range` parameter limits the maximum gain reduction, allowing the compressor to act as a gentle leveller rather than a brick-wall limiter.

### Downward Expansion

In expand mode, the gain computer reduces gain when the signal falls **below** the threshold, acting as a downward expander or noise gate:

```
if inputDB >= threshold + halfKnee:
    expansion = 0                               (above threshold: no expansion)

else if inputDB <= threshold - halfKnee:
    deficit = threshold - inputDB
    expansion = deficit * (ratio - 1)           (full expansion below knee)

else:
    x = threshold + halfKnee - inputDB
    expansion = (ratio - 1) * x^2 / (2 * kneeWidth)   (in knee: quadratic)

expansion = min(expansion, abs(range))          (clamp to range)
output = -expansion                             (negative = gain reduction)
```

## Envelope Follower

The `EnvelopeFollower` smooths the instantaneous gain reduction output from the `GainComputer` using a one-pole filter with separate attack and release coefficients.

### Percentage-Based Controls

Rather than exposing raw millisecond values, attack and release are controlled as percentages (0-100%). These are mapped to time values via an exponential curve:

```
Attack:  ms = 0.1 * (200 / 0.1) ^ (pct / 100)     =>  0% -> 0.1 ms,  100% -> 200 ms
Release: ms = 5.0 * (2000 / 5.0) ^ (pct / 100)     =>  0% -> 5 ms,    100% -> 2000 ms
```

This exponential mapping provides fine control at fast settings and broad sweeps at slow settings.

### Frequency-Dependent Scaling

A key feature of the envelope follower is automatic frequency-dependent timing. Each band's center frequency scales the attack and release times:

```
freqScale = sqrt(1000 / bandFrequency)
actualAttackMs  = baseAttackMs  * freqScale
actualReleaseMs = baseReleaseMs * freqScale
```

This means:
- **Low-frequency bands** (e.g., 80 Hz): `freqScale = sqrt(1000/80) = 3.54x` -- attack and release are approximately 3.5 times slower, preventing the compressor from distorting low-frequency waveforms.
- **Mid-frequency bands** (1000 Hz): `freqScale = 1.0x` -- baseline timing.
- **High-frequency bands** (e.g., 8000 Hz): `freqScale = sqrt(1000/8000) = 0.35x` -- timing is roughly 3 times faster, allowing the compressor to respond to transient detail.

This scaling is applied automatically based on the band's crossover-derived center frequency. The user controls a single percentage knob per band, and the envelope follower adapts its absolute timing to the frequency content of that band.

### One-Pole Smoothing

The time-to-coefficient conversion uses the standard one-pole formula:

```
coefficient = exp(-1 / (time_seconds * sampleRate))
```

The per-sample processing selects the coefficient based on the direction of change:

```
if targetGR < currentGR:
    coeff = attackCoeff      (moving towards more gain reduction)
else:
    coeff = releaseCoeff     (moving towards less gain reduction)

currentGR = coeff * currentGR + (1 - coeff) * targetGR
```

## Level Detection

The `LevelDetector` class converts raw audio samples to a level measurement in dB. It supports two modes:

### Peak Detection

Returns the absolute value of the input sample, converted to dB:

```
level_dB = 20 * log10(|sample|)
```

Peak detection responds instantly to transients and is the default mode.

### RMS Detection

Uses a one-pole lowpass filter to compute a running mean-square estimate:

```
rmsSquared = rmsCoeff * rmsSquared + (1 - rmsCoeff) * sample^2
level_dB = 10 * log10(rmsSquared)
```

The RMS window coefficient is derived from a configurable window length in milliseconds. RMS detection provides a smoother, averaged level measurement that better represents perceived loudness.

## Stereo Linking

The `BandCompressorCore` supports three stereo linking behaviours controlled by the `stereo_link` parameter (0-100%):

| stereo_link | Behaviour                                                                 |
|-------------|---------------------------------------------------------------------------|
| 0%          | **Independent.** Each channel's level is detected and compressed separately. This can cause image shifts but allows maximum channel-specific dynamics control. |
| 100%        | **Fully linked.** The maximum of L and R levels is used for both channels. Gain reduction is identical on both channels, preserving the stereo image. |
| 1-99%       | **Blended.** Each channel's detected level is interpolated towards the max: `linked = independent + linkFactor * (max - independent)`. Partial linking allows some independent dynamics while mostly preserving stereo width. |

## Implementation Status (not yet wired into the engine)

The following parameters exist (so sessions and presets keep them) but are not
yet processed by `MultibandEngine`:

- `oversample` (the `Oversampler` class exists but is not in the signal path,
  and the engine reports zero latency accordingly)
- `process_mode`: Dynamic Phase and Minimum Phase share the zero-latency IIR
  crossover but mix differently; Linear Phase uses the FFT crossover (see below).

Lookahead: the audio path is delayed by the largest lookahead of the active
bands (reported to the host as latency); each band's detector sees the
undelayed signal delayed by (global - band lookahead). Changing the largest
lookahead changes the plugin latency.

Stereo mode, sidechain (Band/Free, external) and audition below are
implemented in `MultibandEngine` (`prepareDetector`, `renderTopology`).
In Mid/Side mode M and S are always detected independently (stereo link is
ignored). Audition replaces the output with what the auditioned band's
detector hears.

## Stereo Modes

Each band can operate in one of two stereo modes:

- **Stereo (L/R):** Compression is applied to the left and right channels directly.
- **Mid/Side:** The signal is encoded to Mid/Side before compression and decoded back to L/R afterwards. This allows independent dynamics control over the center (mid) and sides of the stereo image. Handled by `MidSideProcessor`.

## Sidechain

Each band supports two sidechain modes:

- **Band mode:** The sidechain signal is the band's own audio (after crossover splitting). The compressor reacts to the content of the band itself.
- **Free mode:** A configurable bandpass filter (defined by `sc_freq_lo` and `sc_freq_hi`) is applied to the sidechain signal before detection. This allows the compressor to react to a specific frequency range within the band.

When `sc_external` is enabled, the detector uses audio from the plugin's sidechain input bus instead of the band's own signal. In Band mode that sidechain signal is filtered to the band's edges (LR4); in Free mode to `sc_freq_lo`..`sc_freq_hi`. If the host has not connected the sidechain bus, the band's own signal is used.

## Oversampling

The `Oversampler` wraps JUCE's `juce::dsp::Oversampling<float>` using polyphase IIR half-band filters. Three factors are available:

| Factor | Internal Sample Rate | Latency    | Use Case                                    |
|--------|---------------------|------------|----------------------------------------------|
| 1x     | Base rate           | 0 samples  | Default, lowest CPU                          |
| 2x     | 2 * base rate       | ~8 samples | Reduced aliasing for aggressive compression  |
| 4x     | 4 * base rate       | ~16 samples| Maximum quality, highest CPU cost            |

Oversampling is applied before the crossover bank and removed after summing, so all DSP (crossover filtering + compression) operates at the elevated sample rate. This reduces aliasing artifacts from nonlinear gain changes, particularly at high compression ratios.

## Processing Modes

The plugin offers three crossover phase modes selected by the `process_mode` parameter:

- **Minimum Phase:** the phase-compensated IIR crossover described above. Zero latency; the output is the processed band sum, an allpass of the input (magnitude-flat) when no band changes the gain.
- **Dynamic Phase:** the same crossover, but the output is `input + (processed sum - unprocessed sum)`: only what the bands change is added to the untouched input. With no gain change the output is the input itself, so the crossover's phase shift is only heard where and while a band is working (FabFilter calls this Dynamic Phase). Mix blends against the input. States saved before this change (state version < 3) are loaded as Minimum Phase, which is what they sounded like.
- **Oversampling (Off / 2x / 4x):** `OversampledEngine` keeps one `MultibandEngine` per factor, prepared up front, and wraps the active one in the shared linear-phase `pfs::Oversampler` (integer latency, added to the reported latency). Switching factor restarts the selected engine.
- **Linear Phase:** `LinearPhaseCrossover`, an FFT overlap-save crossover. Each region gets a zero-phase magnitude response built from LR-shaped magnitudes (`|LP| = 1/(1+(f/fc)^p)`, `|HP| = 1-|LP|`, p = slope/6) chained like the IIR cascade, so the regions add up to exactly 1; all kernels share one Blackman window, so the bands sum to a pure delay. Kernel length is 4096 taps at 44.1/48 kHz (8192 at 88.2/96, 16384 at 176.4/192), hop = kernel/4, latency = kernel/2 + hop (3072 samples at 48 kHz), reported to the host. Gaps share one inverse FFT, so the cost is (bands + 1) inverse FFTs per channel per hop. Outputs are keyed by band slot and layout changes are crossfaded over one hop, so the delayed-sum identity holds while editing. Switching to or from Linear Phase changes the latency and restarts the crossover.
