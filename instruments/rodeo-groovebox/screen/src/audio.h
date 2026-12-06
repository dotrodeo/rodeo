// The Rodeo's own sound, on Linux: its USB audio capture (inputs 1 and 2 are the
// mix) through ALSA, on a thread of its own, so the world can move with the music
// as well as with the notes.
//
// The thread finds the Rodeo's card by name (as link.h finds its MIDI port), reads
// 512 frames at a time (11 ms), halves the mix to 24 kHz and, 60 times a second,
// measures the last 21 ms: the level (RMS and peak) and six bands from a
// 512-point FFT. It costs about 1 ms in every 16 of the Zero W's one core, at a
// lower priority than the drawing. The
// screen reads the latest with Get(), which never waits on the device. If the card
// is missing, or stops sending for half a second (unplugged), the thread closes it
// and tries again every two seconds; meanwhile Get() says nothing is fresh and the
// world runs on the notes alone.
//
// Included by main.cpp, inside its namespace (main.cpp includes the standard
// headers first). Without ALSA (a Mac) it never opens.
#pragma once

struct Audio
{
    static constexpr int kBands = 6;
    struct Levels
    {
        float rms = 0, peak = 0;    // 0..1, on a dB scale (kFloorDb to 0 dBFS)
        float bands[kBands] = {};   // the same, per band, low to high
        double at = -10;            // when the thread last measured (GetTime's clock)
    };

    // The bands' edges in Hz: kick, bass, low mids, mids, presence, air
    // (the mix is halved to 24 kHz first: a 512-point FFT then has the same 47 Hz
    // bins as 1024 points at 48 kHz, for half the work, and nothing visual lives above 12 kHz)
    static constexpr float kEdges[kBands + 1] = {30, 120, 300, 800, 2500, 6000, 12000};
    static constexpr float kFloorDb = -60, kRate = 24000;
    static constexpr int   kN = 512, kHop = 400, kPeriod = 512;

    std::mutex        mu;
    Levels            shared;
    std::atomic<bool> quit{false}, open{false};
    std::atomic<int>  analyses{0};      // since the last report
    std::atomic<long> analysis_us{0};   // their total cost, CPU time
    std::atomic<long> thread_us{0};     // the thread's own CPU time, all told

    static long CpuUs() // this thread's CPU time
    {
#ifdef __linux__
        timespec ts;
        clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts);
        return ts.tv_sec * 1000000L + ts.tv_nsec / 1000;
#else
        return 0;
#endif
    }
    std::thread       th;
    std::string       card_name;

    Levels Get()
    {
        std::lock_guard<std::mutex> lock(mu);
        return shared;
    }

    void Start()
    {
        if(getenv("NOAUDIO"))
            return;
        th = std::thread([this] { Run(); });
    }
    void Stop()
    {
        quit = true;
        if(th.joinable())
            th.join();
    }

    // ---- the analysis, on the capture thread

    float ring[kN] = {};   // the mix, the last kN frames
    int   ring_at = 0, since = 0;
    float window[kN];
    float re[kN], im[kN];         // the FFT, in place
    float cos_t[kN / 2], sin_t[kN / 2];
    int   rev[kN];

    static float ToDb01(float power) // mean square (full scale 1) to 0..1
    {
        float db = 10.f * log10f(power + 1e-12f);
        float x  = (db - kFloorDb) / -kFloorDb;
        return x < 0 ? 0 : x > 1 ? 1 : x;
    }

    void Tables()
    {
        for(int i = 0; i < kN; i++)
        {
            window[i] = 0.5f - 0.5f * cosf(6.283185307f * i / (kN - 1));
            int r = 0;
            for(int b = 1, x = i; b < kN; b <<= 1, x >>= 1)
                r = (r << 1) | (x & 1);
            rev[i] = r;
        }
        for(int k = 0; k < kN / 2; k++)
            cos_t[k] = cosf(6.283185307f * k / kN), sin_t[k] = -sinf(6.283185307f * k / kN);
    }

    // Radix 2, in place, its twiddles from the tables: plain floats, since
    // std::complex's multiply goes through a slow library call for NaN's sake
    // (an analysis cost 1 ms on the Zero W that way, 2026-12-05)
    void Fft()
    {
        for(int i = 0; i < kN; i++)
            if(i < rev[i])
                std::swap(re[i], re[rev[i]]), std::swap(im[i], im[rev[i]]);
        for(int len = 2, step = kN / 2; len <= kN; len <<= 1, step >>= 1)
            for(int i = 0; i < kN; i += len)
                for(int k = 0, h = len / 2; k < h; k++)
                {
                    float wr = cos_t[k * step], wi = sin_t[k * step];
                    int   a = i + k, b = a + h;
                    float vr = re[b] * wr - im[b] * wi, vi = re[b] * wi + im[b] * wr;
                    re[b] = re[a] - vr, im[b] = im[a] - vi;
                    re[a] += vr, im[a] += vi;
                }
    }

    void Analyse()
    {
        long  t0 = CpuUs();
        float sum = 0, peak = 0;
        for(int i = 0; i < kN; i++)
        {
            float s = ring[(ring_at + i) % kN];
            sum += s * s;
            peak = fmaxf(peak, fabsf(s));
            re[i] = s * window[i], im[i] = 0;
        }
        Fft();
        Levels l;
        l.rms  = ToDb01(sum / kN);
        l.peak = ToDb01(peak * peak);
        const float hz = kRate / kN, norm = 4.f / ((float)kN * kN); // a full-scale sine: 1 (Hann's gain 1/2)
        for(int b = 0; b < kBands; b++)
        {
            int   lo = std::max(1, (int)lroundf(kEdges[b] / hz)), hi = std::max(lo + 1, (int)lroundf(kEdges[b + 1] / hz));
            float p  = 0;
            for(int k = lo; k < hi && k < kN / 2; k++)
                p += re[k] * re[k] + im[k] * im[k];
            l.bands[b] = ToDb01(p * norm);
        }
        l.at = GetTime();
        {
            std::lock_guard<std::mutex> lock(mu);
            shared = l;
        }
        analyses++;
        analysis_us += CpuUs() - t0;
    }

#ifdef __linux__
    snd_pcm_t* Open(int& channels)
    {
        int card = -1;
        while(snd_card_next(&card) == 0 && card >= 0)
        {
            char* name = nullptr;
            if(snd_card_get_name(card, &name) < 0)
                continue;
            bool rodeo = strstr(name, "Groovebox") || strstr(name, "Rodeo");
            std::string n = name;
            free(name);
            if(!rodeo)
                continue;
            char dev[32];
            snprintf(dev, sizeof dev, "hw:%d,0", card);
            snd_pcm_t* pcm = nullptr;
            if(snd_pcm_open(&pcm, dev, SND_PCM_STREAM_CAPTURE, SND_PCM_NONBLOCK) < 0)
                continue;
            snd_pcm_hw_params_t* hw;
            snd_pcm_hw_params_alloca(&hw);
            unsigned          rate = 48000, ch = 4;
            snd_pcm_uframes_t period = kPeriod, buffer = kPeriod * 8;
            bool ok = snd_pcm_hw_params_any(pcm, hw) >= 0
                      && snd_pcm_hw_params_set_access(pcm, hw, SND_PCM_ACCESS_RW_INTERLEAVED) >= 0
                      && snd_pcm_hw_params_set_format(pcm, hw, SND_PCM_FORMAT_S16_LE) >= 0
                      && snd_pcm_hw_params_set_channels_near(pcm, hw, &ch) >= 0 && ch >= 2
                      && snd_pcm_hw_params_set_rate_near(pcm, hw, &rate, nullptr) >= 0 && rate == 48000
                      && snd_pcm_hw_params_set_period_size_near(pcm, hw, &period, nullptr) >= 0
                      && snd_pcm_hw_params_set_buffer_size_near(pcm, hw, &buffer) >= 0
                      && snd_pcm_hw_params(pcm, hw) >= 0 && snd_pcm_prepare(pcm) >= 0 && snd_pcm_start(pcm) >= 0;
            if(!ok)
            {
                snd_pcm_close(pcm);
                continue;
            }
            channels  = (int)ch;
            card_name = n + " (" + dev + ")";
            printf("audio: capturing %s, %d channels, period %d frames\n", card_name.c_str(), channels, (int)period);
            fflush(stdout);
            return pcm;
        }
        return nullptr;
    }

    void Run()
    {
        Tables();
        // below the drawing: it needs half a millisecond in every 16, and ALSA holds 85 ms
        setpriority(PRIO_PROCESS, (id_t)syscall(SYS_gettid), 10);
        std::vector<int16_t> buf;
        bool                 said_missing = false;
        while(!quit)
        {
            int        channels = 0;
            snd_pcm_t* pcm      = Open(channels);
            if(!pcm)
            {
                if(!said_missing)
                    printf("audio: no Rodeo capture device; the world follows the notes alone\n"), fflush(stdout);
                said_missing = true;
                for(int i = 0; i < 20 && !quit; i++) // two seconds, in steps, so quitting is quick
                    std::this_thread::sleep_for(std::chrono::milliseconds(100));
                continue;
            }
            said_missing = false;
            open         = true;
            buf.resize(kPeriod * channels);
            auto last_data = std::chrono::steady_clock::now();
            while(!quit)
            {
                snd_pcm_sframes_t got = snd_pcm_readi(pcm, buf.data(), kPeriod);
                if(got == -EAGAIN)
                {
                    snd_pcm_wait(pcm, 100);
                    if(std::chrono::steady_clock::now() - last_data > std::chrono::milliseconds(500))
                    {
                        printf("audio: the capture stopped; closing it\n"), fflush(stdout);
                        break;
                    }
                    continue;
                }
                if(got < 0)
                {
                    if(snd_pcm_recover(pcm, (int)got, 1) < 0 || got == -ENODEV)
                    {
                        printf("audio: capture lost (%s)\n", snd_strerror((int)got)), fflush(stdout);
                        break;
                    }
                    snd_pcm_start(pcm);
                    continue;
                }
                last_data = std::chrono::steady_clock::now();
                thread_us = CpuUs();
                for(int f = 0; f + 1 < got; f += 2) // two frames to one: 24 kHz
                {
                    const int16_t* a = &buf[f * channels];
                    const int16_t* b = a + channels;
                    ring[ring_at] = (a[0] + a[1] + b[0] + b[1]) * (0.25f / 32768.f); // inputs 1 and 2: the mix
                    ring_at       = (ring_at + 1) % kN;
                    if(++since >= kHop)
                    {
                        since = 0;
                        Analyse();
                    }
                }
            }
            snd_pcm_close(pcm);
            open = false;
            for(int i = 0; i < 20 && !quit; i++)
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
    }
#else
    void Run() {}
#endif
} audio;
