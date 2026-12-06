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
// HDMI out (optional, off unless HDMI_AUDIO=1, or `hdmi` set at run time): the
// same thread plays the mix out of the Pi's HDMI as well, for a display or TV
// with speakers. The Zero W's HDMI takes only IEC958 subframes, so it opens
// plughw, which converts (HDMI_AUDIO_DEVICE overrides it). Not the "hdmi:" alias:
// that comes from the card's own config, which ALSA reads once, at the first
// open; the screen starts before the card is there, so it would never be found
// (2026-12-06). About 3 % of
// the core. The Rodeo's USB clock and the Pi's HDMI clock differ by some ppm, so
// a linear resampler, trimmed by how full the HDMI buffer is, keeps the fill at
// kHdmiTarget instead of drifting into an underrun every few minutes. Latency
// from the Rodeo is ~40 ms plus the display's own (often more, outside a game
// mode). While it's on, the thread runs SCHED_FIFO (the service's LimitRTPRIO)
// above the drawing, which it can afford: ~1 ms in every 11.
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

    // HDMI out: `hdmi` asks for it (the screen or the Rodeo can flip it at any
    // time); the rest says how it's going
    static constexpr int kHdmiTarget = 1024, kHdmiBuffer = 4096; // frames, before each write
    std::atomic<bool>  hdmi{false}, hdmi_open{false};
    std::atomic<int>   hdmi_xruns{0};   // underruns, since the last report
    std::atomic<int>   hdmi_fill{0};    // frames queued, smoothed
    std::atomic<float> hdmi_ppm{0};     // the resampler's trim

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
        const char* h = getenv("HDMI_AUDIO");
        hdmi = h && atoi(h) != 0;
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


    // ---- HDMI out, on the capture thread

    snd_pcm_t* out = nullptr;
    float      out_fill = kHdmiTarget; // frames queued before a write, smoothed
    float      rs_pos = 0, rs_prev[2] = {}; // the resampler: where between prev and the next frame
    std::vector<int16_t> out_buf;
    std::chrono::steady_clock::time_point out_retry{};
    bool       out_said_missing = false;

    void Priority(bool high) // above the drawing while HDMI plays, below it otherwise
    {
        sched_param sp{};
        if(high)
        {
            sp.sched_priority = 10;
            if(pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp) == 0)
                return;
            printf("audio: no SCHED_FIFO (%s); HDMI may underrun while the screen is busy\n", strerror(errno)), fflush(stdout);
        }
        pthread_setschedparam(pthread_self(), SCHED_OTHER, &sp);
        // below the drawing: it needs half a millisecond in every 16, and ALSA holds 85 ms
        setpriority(PRIO_PROCESS, (id_t)syscall(SYS_gettid), 10);
    }

    void OutPrefill()
    {
        std::vector<int16_t> zeros(kHdmiTarget * 2, 0);
        snd_pcm_writei(out, zeros.data(), kHdmiTarget);
        out_fill = kHdmiTarget;
    }

    void OutOpen()
    {
        if(std::chrono::steady_clock::now() < out_retry)
            return;
        out_retry           = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        const char* env     = getenv("HDMI_AUDIO_DEVICE");
        std::string dev     = env ? env : "plughw:CARD=vc4hdmi,DEV=0";
        snd_pcm_t*  pcm     = nullptr;
        int         err     = snd_pcm_open(&pcm, dev.c_str(), SND_PCM_STREAM_PLAYBACK, SND_PCM_NONBLOCK);
        if(err >= 0)
        {
            snd_pcm_hw_params_t* hw;
            snd_pcm_hw_params_alloca(&hw);
            unsigned          rate = 48000;
            snd_pcm_uframes_t period = 256, buffer = kHdmiBuffer;
            snd_pcm_sw_params_t* sw;
            snd_pcm_sw_params_alloca(&sw);
            bool ok = (err = snd_pcm_hw_params_any(pcm, hw)) >= 0
                      && (err = snd_pcm_hw_params_set_access(pcm, hw, SND_PCM_ACCESS_RW_INTERLEAVED)) >= 0
                      && (err = snd_pcm_hw_params_set_format(pcm, hw, SND_PCM_FORMAT_S16_LE)) >= 0
                      && (err = snd_pcm_hw_params_set_channels(pcm, hw, 2)) >= 0
                      && (err = snd_pcm_hw_params_set_rate(pcm, hw, rate, 0)) >= 0
                      && (err = snd_pcm_hw_params_set_period_size_near(pcm, hw, &period, nullptr)) >= 0
                      && (err = snd_pcm_hw_params_set_buffer_size_near(pcm, hw, &buffer)) >= 0
                      && (err = snd_pcm_hw_params(pcm, hw)) >= 0
                      && (err = snd_pcm_sw_params_current(pcm, sw)) >= 0
                      && (err = snd_pcm_sw_params_set_start_threshold(pcm, sw, kHdmiTarget)) >= 0
                      && (err = snd_pcm_sw_params(pcm, sw)) >= 0
                      && (err = snd_pcm_prepare(pcm)) >= 0 && (int)buffer >= kHdmiTarget + 2 * kPeriod;
            if(ok)
            {
                out = pcm;
                OutPrefill();
                rs_pos = 0, rs_prev[0] = rs_prev[1] = 0;
                out_said_missing = false;
                hdmi_open = true;
                Priority(true);
                printf("audio: playing to %s too, buffer %d frames, period %d\n", dev.c_str(), (int)buffer, (int)period);
                fflush(stdout);
                return;
            }
            snd_pcm_close(pcm);
        }
        if(!out_said_missing)
            printf("audio: can't play to %s (%s); trying every 2 s\n", dev.c_str(), snd_strerror(err)), fflush(stdout);
        out_said_missing = true;
    }

    void OutClose()
    {
        if(!out)
            return;
        snd_pcm_drop(out);
        snd_pcm_close(out);
        out       = nullptr;
        hdmi_open = false;
        Priority(false);
        printf("audio: HDMI off\n"), fflush(stdout);
    }

    // One capture period's frames (interleaved, `channels` each; inputs 1 and 2
    // are the mix) to HDMI, resampled by a hair to hold the queue at kHdmiTarget
    void OutWrite(const int16_t* in, int frames, int channels)
    {
        snd_pcm_sframes_t avail = snd_pcm_avail_update(out);
        if(avail == -EPIPE || snd_pcm_state(out) == SND_PCM_STATE_XRUN)
        {
            hdmi_xruns++;
            snd_pcm_prepare(out);
            OutPrefill();
            avail = snd_pcm_avail_update(out);
        }
        if(avail < 0)
        {
            if(avail == -ENODEV || snd_pcm_recover(out, (int)avail, 1) < 0)
            {
                printf("audio: HDMI lost (%s)\n", snd_strerror((int)avail)), fflush(stdout);
                OutClose();
            }
            return;
        }
        float fill = (float)(kHdmiBuffer - avail);
        out_fill += 0.02f * (fill - out_fill); // ~0.5 s at 94 writes a second
        // more queued than wanted: step a little faster through the input, and
        // the other way round; at most 2000 ppm (inaudible), 50 frames off: 100 ppm
        float trim = fmaxf(-0.002f, fminf(0.002f, (out_fill - kHdmiTarget) * 2e-6f));
        hdmi_fill  = (int)out_fill;
        hdmi_ppm   = trim * 1e6f;
        float step = 1.f + trim;

        out_buf.resize((frames + 8) * 2);
        int n = 0;
        for(int f = 0; f < frames; f++)
        {
            const int16_t* x = &in[f * channels];
            while(rs_pos < 1.f && n < frames + 8)
            {
                out_buf[n * 2]     = (int16_t)lrintf(rs_prev[0] + (x[0] - rs_prev[0]) * rs_pos);
                out_buf[n * 2 + 1] = (int16_t)lrintf(rs_prev[1] + (x[1] - rs_prev[1]) * rs_pos);
                n++;
                rs_pos += step;
            }
            rs_pos -= 1.f;
            rs_prev[0] = x[0], rs_prev[1] = x[1];
        }
        if(n > avail) // nearly full (the display stalled?): drop what doesn't fit
            n = (int)avail;
        snd_pcm_sframes_t w = snd_pcm_writei(out, out_buf.data(), n);
        if(w == -EPIPE)
            hdmi_xruns++, snd_pcm_prepare(out), OutPrefill();
    }

    void Run()
    {
        Tables();
        Priority(false);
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
                if(hdmi && !out)
                {
                    OutOpen();
                    // opening HDMI can take longer than the stall check allows
                    last_data = std::chrono::steady_clock::now();
                }
                else if(!hdmi && out)
                    OutClose();
                if(out)
                    OutWrite(buf.data(), (int)got, channels);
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
            OutClose(); // with no Rodeo, nothing to play
            open = false;
            for(int i = 0; i < 20 && !quit; i++)
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
    }
#else
    void Run() {}
#endif
    // A line for the frame-rate report (F): how HDMI out is going, or nothing
    std::string HdmiReport()
    {
        if(!hdmi_open)
            return hdmi ? "  hdmi: asked for, not open\n" : "";
        char line[96];
        snprintf(line, sizeof line, "  hdmi: queue %d frames, trim %+.0f ppm, %d underruns\n", (int)hdmi_fill,
                 (float)hdmi_ppm, hdmi_xruns.exchange(0));
        return line;
    }
} audio;
