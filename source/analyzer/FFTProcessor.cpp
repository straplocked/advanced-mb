/*
 * Advanced MB - Open-source multiband compressor plugin
 * Copyright (C) 2024-2026 Advanced MB contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "FFTProcessor.h"
#include <cmath>
#include <algorithm>

FFTProcessor::FFTProcessor()
{
    for (int i = 0; i < (int)transforms.size(); ++i)
        transforms[(size_t)i] = std::make_unique<Transform>(kMinOrder + i);
}

void FFTProcessor::setOrder(int newOrder)
{
    newOrder = std::clamp(newOrder, kMinOrder, kMaxOrder);
    if (newOrder == fftOrder)
        return;
    fftOrder = newOrder;
    fftSize = 1 << newOrder;
    reset();
}

void FFTProcessor::prepare(double sampleRate, int)
{
    currentSampleRate = sampleRate;
    ringBuffer.assign((size_t)1 << kMaxOrder, 0.0f);
    ringWritePos = 0;
    fftData.assign((size_t)2 << kMaxOrder, 0.0f);
    // Seed at the analyser floor: an unwritten buffer must read as silence,
    // not as 0 dBFS (which would paint a full-scale line across the display).
    magnitudeBuffer.resize((size_t)kMaxBins + 1, Constants::kAnalyzerMinDB);
}

void FFTProcessor::reset()
{
    std::fill(ringBuffer.begin(), ringBuffer.end(), 0.0f);
    ringWritePos = 0;
}

void FFTProcessor::pushSamples(const juce::AudioBuffer<float>& buffer, int numSamples)
{
    int numChannels = buffer.getNumChannels();
    if (numChannels == 0) return;
    const int hopSize = fftSize / 2;
    float invChannels = 1.0f / (float)numChannels;
    for (int i = 0; i < numSamples; ++i)
    {
        float sample = 0.0f;
        for (int ch = 0; ch < numChannels; ++ch)
            sample += buffer.getReadPointer(ch)[i];
        sample *= invChannels;
        ringBuffer[(size_t)ringWritePos] = sample;
        ++ringWritePos;
        if (ringWritePos >= fftSize)
        {
            performFFT();
            std::copy(ringBuffer.begin() + hopSize, ringBuffer.begin() + fftSize, ringBuffer.begin());
            ringWritePos = hopSize;
        }
    }
}

void FFTProcessor::performFFT()
{
    std::copy(ringBuffer.begin(), ringBuffer.begin() + fftSize, fftData.begin());
    std::fill(fftData.begin() + fftSize, fftData.end(), 0.0f);
    auto& [fft, window] = *transforms[(size_t)(fftOrder - kMinOrder)];
    window.multiplyWithWindowingTable(fftData.data(), (size_t)fftSize);
    fft.performFrequencyOnlyForwardTransform(fftData.data(), true);
    const int numBins = fftSize / 2 + 1;
    float* dest = magnitudeBuffer.getWritePointer();
    float fftSizeF = (float)fftSize;
    for (int bin = 0; bin < numBins; ++bin)
    {
        float mag = fftData[(size_t)bin] / fftSizeF;
        if (bin > 0 && bin < numBins - 1) mag *= 2.0f;
        float dB = 20.0f * std::log10(std::max(mag, 1e-10f));
        dest[bin] = std::max(dB, Constants::kAnalyzerMinDB);
    }
    dest[kFFTSizeIndex] = (float)fftSize;
    magnitudeBuffer.finishWrite();
}
