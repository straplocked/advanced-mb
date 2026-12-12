/*
 * Advanced MB - Open-source multiband compressor plugin
 * Copyright (C) 2024-2026 Advanced MB contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once
#include <algorithm>
#include <vector>

/** Fixed-capacity integer-sample delay line (allocation only in prepare). */
class DelayLine
{
public:
    void prepare (int maxDelaySamples)
    {
        buffer.assign ((size_t) std::max (maxDelaySamples, 0) + 1, 0.0f);
        writePos = 0;
    }

    void reset()
    {
        std::fill (buffer.begin(), buffer.end(), 0.0f);
        writePos = 0;
    }

    /** Delay `data` in place by `delay` samples (clamped to capacity). */
    void process (float* data, int numSamples, int delay) noexcept
    {
        const int size = (int) buffer.size();
        if (size <= 1)
            return;
        delay = std::clamp (delay, 0, size - 1);
        if (delay == 0)
        {
            // keep history current so a later non-zero delay is continuous
            for (int i = 0; i < numSamples; ++i)
            {
                buffer[(size_t) writePos] = data[i];
                writePos = writePos + 1 == size ? 0 : writePos + 1;
            }
            return;
        }
        for (int i = 0; i < numSamples; ++i)
        {
            buffer[(size_t) writePos] = data[i];
            int readPos = writePos - delay;
            if (readPos < 0)
                readPos += size;
            data[i] = buffer[(size_t) readPos];
            writePos = writePos + 1 == size ? 0 : writePos + 1;
        }
    }

private:
    std::vector<float> buffer;
    int writePos = 0;
};
