/*
 * Advanced MB - Open-source multiband compressor plugin
 * Copyright (C) 2024-2026 Advanced MB contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "ParameterLayout.h"
#include "ParameterIDs.h"
#include "../utils/Constants.h"
#include <cmath>

namespace
{
    /** Log-scaled frequency. Both ends are exact, so a band can sit right at the edge. */
    juce::NormalisableRange<float> frequencyRange()
    {
        return { Constants::kMinFrequency, Constants::kMaxFrequency,
                 [] (float lo, float hi, float n) { return n <= 0.0f ? lo : n >= 1.0f ? hi : (float) (lo * std::pow ((double) hi / lo, (double) n)); },
                 [] (float lo, float hi, float v) { return (float) (std::log ((double) v / lo) / std::log ((double) hi / lo)); } };
    }
}

juce::AudioProcessorValueTreeState::ParameterLayout ParameterLayout::createLayout()
{
    std::vector<std::unique_ptr<juce::RangedAudioParameter>> params;

    // Global parameters
    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        ParameterIDs::Global::processMode, "Processing Mode",
        juce::StringArray{"Dynamic Phase", "Linear Phase", "Minimum Phase"}, 0));

    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        ParameterIDs::Global::oversample, "Oversampling",
        juce::StringArray{"1x", "2x", "4x"}, 0));

    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        ParameterIDs::Global::analyzerMode, "Analyzer",
        juce::StringArray{"Off", "Pre", "Post", "Pre+Post"}, 3)); // Pre+Post by default, like the EQ

    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        ParameterIDs::Global::globalOutput, "Global Output",
        juce::NormalisableRange<float>(Constants::kMinGlobalOutput, Constants::kMaxGlobalOutput, 0.1f),
        Constants::kDefaultGlobalOutput));

    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        ParameterIDs::Global::mix, "Mix",
        juce::NormalisableRange<float>(Constants::kMinMix, Constants::kMaxMix, 0.1f),
        Constants::kDefaultMix));

    params.push_back(std::make_unique<juce::AudioParameterInt>(
        ParameterIDs::Global::numBands, "Num Bands", 0, Constants::kMaxBands, Constants::kDefaultNumBands));

    params.push_back(std::make_unique<juce::AudioParameterBool>(
        ParameterIDs::Global::midiLearn, "MIDI Learn", false));

    // Per-crossover parameters (5 crossovers)
    for (int i = 0; i < Constants::kMaxCrossovers; ++i)
    {
        float defaultFreq;
        switch (i)
        {
            case 0: defaultFreq = Constants::kDefaultCrossover1; break;
            case 1: defaultFreq = Constants::kDefaultCrossover2; break;
            case 2: defaultFreq = Constants::kDefaultCrossover3; break;
            case 3: defaultFreq = Constants::kDefaultCrossover4; break;
            case 4: defaultFreq = Constants::kDefaultCrossover5; break;
            default: defaultFreq = 1000.0f; break;
        }

        params.push_back(std::make_unique<juce::AudioParameterFloat>(
            ParameterIDs::crossoverParam(i, ParameterIDs::Crossover::frequency),
            "Crossover " + juce::String(i + 1) + " Freq",
            juce::NormalisableRange<float>(Constants::kMinFrequency, Constants::kMaxFrequency, 0.1f, 0.25f),
            defaultFreq));

        params.push_back(std::make_unique<juce::AudioParameterChoice>(
            ParameterIDs::crossoverParam(i, ParameterIDs::Crossover::slope),
            "Crossover " + juce::String(i + 1) + " Slope",
            juce::StringArray{"6 dB/oct", "12 dB/oct", "18 dB/oct", "24 dB/oct", "36 dB/oct", "48 dB/oct"}, 3));
    }

    // Per-band parameters (6 bands)
    for (int i = 0; i < Constants::kMaxBands; ++i)
    {
        juce::String prefix = "Band " + juce::String(i + 1) + " ";

        params.push_back(std::make_unique<juce::AudioParameterBool>(
            ParameterIDs::bandParam(i, ParameterIDs::Band::enabled),
            prefix + "Enabled", true));

        params.push_back(std::make_unique<juce::AudioParameterChoice>(
            ParameterIDs::bandParam(i, ParameterIDs::Band::mode),
            prefix + "Mode",
            juce::StringArray{"Compress", "Expand"}, 0));

        params.push_back(std::make_unique<juce::AudioParameterFloat>(
            ParameterIDs::bandParam(i, ParameterIDs::Band::threshold),
            prefix + "Threshold",
            juce::NormalisableRange<float>(Constants::kMinThreshold, Constants::kMaxThreshold, 0.1f),
            Constants::kDefaultThreshold));

        params.push_back(std::make_unique<juce::AudioParameterFloat>(
            ParameterIDs::bandParam(i, ParameterIDs::Band::range),
            prefix + "Range",
            juce::NormalisableRange<float>(Constants::kMinRange, Constants::kMaxRange, 0.1f),
            Constants::kDefaultRange));

        params.push_back(std::make_unique<juce::AudioParameterFloat>(
            ParameterIDs::bandParam(i, ParameterIDs::Band::ratio),
            prefix + "Ratio",
            juce::NormalisableRange<float>(Constants::kMinRatio, Constants::kMaxRatio, 0.01f, 0.3f),
            Constants::kDefaultRatio));

        params.push_back(std::make_unique<juce::AudioParameterFloat>(
            ParameterIDs::bandParam(i, ParameterIDs::Band::attack),
            prefix + "Attack",
            juce::NormalisableRange<float>(Constants::kMinAttackMs, Constants::kMaxAttackMs, 0.01f, 0.25f),
            Constants::kDefaultAttackMs));

        params.push_back(std::make_unique<juce::AudioParameterFloat>(
            ParameterIDs::bandParam(i, ParameterIDs::Band::release),
            prefix + "Release",
            juce::NormalisableRange<float>(Constants::kMinReleaseMs, Constants::kMaxReleaseMs, 0.1f, 0.25f),
            Constants::kDefaultReleaseMs));

        params.push_back(std::make_unique<juce::AudioParameterFloat>(
            ParameterIDs::bandParam(i, ParameterIDs::Band::outputGain),
            prefix + "Output",
            juce::NormalisableRange<float>(Constants::kMinOutputGain, Constants::kMaxOutputGain, 0.1f),
            Constants::kDefaultOutputGain));

        params.push_back(std::make_unique<juce::AudioParameterFloat>(
            ParameterIDs::bandParam(i, ParameterIDs::Band::knee),
            prefix + "Knee",
            juce::NormalisableRange<float>(Constants::kMinKnee, Constants::kMaxKnee, 0.1f),
            Constants::kDefaultKnee));

        params.push_back(std::make_unique<juce::AudioParameterFloat>(
            ParameterIDs::bandParam(i, ParameterIDs::Band::lookahead),
            prefix + "Lookahead",
            juce::NormalisableRange<float>(Constants::kMinLookahead, Constants::kMaxLookahead, 0.1f),
            Constants::kDefaultLookahead));

        params.push_back(std::make_unique<juce::AudioParameterFloat>(
            ParameterIDs::bandParam(i, ParameterIDs::Band::stereoLink),
            prefix + "Stereo Link",
            juce::NormalisableRange<float>(Constants::kMinStereoLink, Constants::kMaxStereoLink, 0.1f),
            Constants::kDefaultStereoLink));

        params.push_back(std::make_unique<juce::AudioParameterChoice>(
            ParameterIDs::bandParam(i, ParameterIDs::Band::stereoMode),
            prefix + "Stereo Mode",
            juce::StringArray{"Stereo", "Mid/Side"}, 0));

        params.push_back(std::make_unique<juce::AudioParameterChoice>(
            ParameterIDs::bandParam(i, ParameterIDs::Band::scMode),
            prefix + "SC Mode",
            juce::StringArray{"Band", "Free"}, 0));

        params.push_back(std::make_unique<juce::AudioParameterFloat>(
            ParameterIDs::bandParam(i, ParameterIDs::Band::scFreqLo),
            prefix + "SC Lo",
            juce::NormalisableRange<float>(Constants::kMinSCFreq, Constants::kMaxSCFreq, 0.1f, 0.25f),
            Constants::kDefaultSCFreqLo));

        params.push_back(std::make_unique<juce::AudioParameterFloat>(
            ParameterIDs::bandParam(i, ParameterIDs::Band::scFreqHi),
            prefix + "SC Hi",
            juce::NormalisableRange<float>(Constants::kMinSCFreq, Constants::kMaxSCFreq, 0.1f, 0.25f),
            Constants::kDefaultSCFreqHi));

        params.push_back(std::make_unique<juce::AudioParameterBool>(
            ParameterIDs::bandParam(i, ParameterIDs::Band::scExternal),
            prefix + "SC External", false));

        params.push_back(std::make_unique<juce::AudioParameterBool>(
            ParameterIDs::bandParam(i, ParameterIDs::Band::audition),
            prefix + "Audition", false));

        params.push_back(std::make_unique<juce::AudioParameterBool>(
            ParameterIDs::bandParam(i, ParameterIDs::Band::autoGain),
            prefix + "Auto Gain", false));
    }

    // Later additions go to the end, so hosts that count parameters keep their automation
    const auto add = [&params] (auto parameter) { params.push_back(std::move(parameter)); };
    using Float = juce::AudioParameterFloat;
    using Bool = juce::AudioParameterBool;
    using Choice = juce::AudioParameterChoice;
    using Range = juce::NormalisableRange<float>;

    add(std::make_unique<Float>(ParameterIDs::Global::inputGain, "Input Gain",
                                Range(Constants::kMinGlobalOutput, Constants::kMaxGlobalOutput, 0.1f), 0.0f));
    add(std::make_unique<Float>(ParameterIDs::Global::inputPan, "Input Pan", Range(-100.0f, 100.0f, 0.1f), 0.0f));
    add(std::make_unique<Float>(ParameterIDs::Global::outputPan, "Output Pan", Range(-100.0f, 100.0f, 0.1f), 0.0f));
    add(std::make_unique<Bool>(ParameterIDs::Global::lookaheadOn, "Lookahead Enabled", true));
    add(std::make_unique<Bool>(ParameterIDs::Global::bypass, "Bypass", false));

    const juce::StringArray slopes {"6 dB/oct", "12 dB/oct", "18 dB/oct", "24 dB/oct", "36 dB/oct", "48 dB/oct"};
    for (int i = 0; i < Constants::kMaxBands; ++i)
    {
        const juce::String prefix = "Band " + juce::String(i + 1) + " ";
        const auto id = [i] (const juce::String& suffix) { return ParameterIDs::bandParam(i, suffix); };

        add(std::make_unique<Bool>(id(ParameterIDs::Band::used), prefix + "Used", false));
        add(std::make_unique<Float>(id(ParameterIDs::Band::loFreq), prefix + "Low Edge", frequencyRange(), Constants::kMinFrequency));
        add(std::make_unique<Float>(id(ParameterIDs::Band::hiFreq), prefix + "High Edge", frequencyRange(), Constants::kMaxFrequency));
        add(std::make_unique<Choice>(id(ParameterIDs::Band::loSlope), prefix + "Low Slope", slopes, 3));
        add(std::make_unique<Choice>(id(ParameterIDs::Band::hiSlope), prefix + "High Slope", slopes, 3));
        add(std::make_unique<Bool>(id(ParameterIDs::Band::solo), prefix + "Solo", false));
        add(std::make_unique<Bool>(id(ParameterIDs::Band::mute), prefix + "Mute", false));
        add(std::make_unique<Float>(id(ParameterIDs::Band::msFocus), prefix + "Mid/Side Only", Range(-100.0f, 100.0f, 0.1f), 0.0f));
        add(std::make_unique<Float>(id(ParameterIDs::Band::msBalance), prefix + "Mid/Side Balance",
                                    Range(-Constants::kMaxMsBalance, Constants::kMaxMsBalance, 0.1f), 0.0f));
        add(std::make_unique<Bool>(id(ParameterIDs::Band::adaptive), prefix + "Adaptive Timing", false));
    }

    return { params.begin(), params.end() };
}
