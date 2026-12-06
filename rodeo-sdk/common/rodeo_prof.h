// Where the audio callback's time goes: a profile by section.
//
// The callback marks the end of each section it runs; the time since the last
// mark is charged to that section. Every `period` blocks the totals are kept as
// the latest profile, as a share of the block's time (1.0 = the whole block), and
// started again. The main loop reads the latest with Latest().
//
//   rodeo::AudioProfile<kSections> prof;
//   prof.Init(daisy::System::GetTick, daisy::System::GetTickFreq(), sample_rate, block);
//
//   void AudioCallback(...)
//   {
//       prof.Start();
//       ...;  prof.Mark(kSeq);
//       ...;  prof.Mark(kSynth);
//       prof.EndBlock();
//   }
//
// Without Init() (the host tests) every call does nothing.
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace rodeo
{
template <int N>
class AudioProfile
{
  public:
    struct Snapshot
    {
        float    share[N]; // each section's average, of the block's time
        float    total;    // all of them
        float    peak;     // the longest block
        uint32_t blocks;   // over how many; 0 before the first period
    };

    void Init(uint32_t (*tick)(), uint32_t tick_hz, float sample_rate, size_t block,
              uint32_t period_blocks = 0)
    {
        tick_   = tick;
        budget_ = (float)tick_hz * block / sample_rate;
        period_ = period_blocks ? period_blocks : (uint32_t)(sample_rate / block); // a second
        Clear();
    }

    void Start()
    {
        if(tick_)
            t0_ = last_ = tick_();
    }

    /** The time since Start() or the last Mark(), to section s. */
    void Mark(int s)
    {
        if(!tick_)
            return;
        uint32_t now = tick_();
        if(s >= 0 && s < N)
            acc_[s] += now - last_;
        last_ = now;
    }

    void EndBlock()
    {
        if(!tick_)
            return;
        uint32_t whole = last_ - t0_;
        if(whole > peak_)
            peak_ = whole;
        if(++blocks_ < period_)
            return;
        Snapshot s;
        float    k = 1.f / (budget_ * blocks_);
        s.total    = 0.f;
        for(int i = 0; i < N; i++)
        {
            s.share[i] = acc_[i] * k;
            s.total += s.share[i];
        }
        s.peak   = peak_ / budget_;
        s.blocks = blocks_;
        latest_[w_ ^ 1] = s; // the copy the main loop isn't reading
        w_ ^= 1;
        Clear();
    }

    /** The latest period's profile. From the main loop. */
    Snapshot Latest() const { return latest_[w_]; }

  private:
    void Clear()
    {
        for(auto& a : acc_)
            a = 0;
        blocks_ = 0;
        peak_   = 0;
    }

    uint32_t (*tick_)() = nullptr;
    float             budget_ = 1.f; // ticks in a block
    uint32_t          period_ = 3000;
    uint32_t          t0_ = 0, last_ = 0;
    uint64_t          acc_[N] = {};
    uint32_t          blocks_ = 0, peak_ = 0;
    Snapshot          latest_[2] = {};
    volatile int      w_ = 0;
};
} // namespace rodeo
