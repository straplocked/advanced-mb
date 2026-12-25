/*
 * Advanced MB - Open-source multiband compressor plugin
 * Copyright (C) 2024-2026 Advanced MB contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#pragma once
#include <juce_dsp/juce_dsp.h>
#include <pfs_core/pfs_core.h>
#include "../utils/Constants.h"
#include <array>
#include <memory>
#include <vector>

class FFTProcessor
{
public:
    FFTProcessor();
    void prepare(double sampleRate, int maxBlockSize);
    void reset();
    void pushSamples(const juce::AudioBuffer<float>& buffer, int numSamples);
    pfs::TripleBuffer<float>& getMagnitudeBuffer() { return magnitudeBuffer; }
    const pfs::TripleBuffer<float>& getMagnitudeBuffer() const { return magnitudeBuffer; }
    /** Audio thread: window size 2^order, taken up from the next samples on. */
    void setOrder(int newOrder);
    /** UI thread: size of the window that a frame of the magnitude buffer comes from. */
    static int getFFTSize(const float* frame) { return (int) frame[kFFTSizeIndex]; }

    static constexpr int kMinOrder = 10, kMaxOrder = 13, kDefaultOrder = Constants::kFFTOrder;
    static constexpr int kMaxBins = (1 << (kMaxOrder - 1)) + 1;
    double getSampleRate() const { return currentSampleRate; }
private:
    void performFFT();
    static constexpr int kFFTSizeIndex = kMaxBins;     // in a frame, after the magnitudes

    struct Transform
    {
        explicit Transform(int order) : fft(order), window((size_t)1 << order, juce::dsp::WindowingFunction<float>::hann) {}
        juce::dsp::FFT fft;
        juce::dsp::WindowingFunction<float> window;
    };
    std::array<std::unique_ptr<Transform>, kMaxOrder - kMinOrder + 1> transforms;
    int fftOrder = kDefaultOrder;
    int fftSize = 1 << kDefaultOrder;
    std::vector<float> ringBuffer;
    int ringWritePos = 0;
    std::vector<float> fftData;
    pfs::TripleBuffer<float> magnitudeBuffer;
    double currentSampleRate = 44100.0;
};
