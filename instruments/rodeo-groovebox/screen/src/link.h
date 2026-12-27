// The link to the Rodeo, on Linux: its USB MIDI port through ALSA's raw MIDI,
// speaking what the browser screen speaks (../screen-web/index.html):
//
//   - the host protocol: hello (the parameters), the state stream (tempo, track,
//     page, patterns, mutes, the step cursor, pattern revisions, the kit) and the
//     pattern command (20) whenever a track's revision moves;
//   - MIDI clock, Start and Stop: the playhead;
//   - a note per step, channel = track: the hits that drive the world.
//
// Included by main.cpp, inside its namespace: it writes `model` and calls Hit().
// Without ALSA (a Mac) it never connects, and the demo plays.
#pragma once
#include <map>
#include <string>
#include <vector>
#ifdef __linux__
#include <alsa/asoundlib.h>
#endif

// ------------------------------------------------------------------ a small JSON reader
// Enough for the Rodeo's replies: objects, arrays, numbers, strings, no escapes
// but \" and \\ (the firmware's strings have none).

struct Json
{
    enum Kind
    {
        Null,
        Num,
        Str,
        Arr,
        Obj,
    } kind = Null;
    double                      num = 0;
    std::string                 str;
    std::vector<Json>           arr;
    std::map<std::string, Json> obj;

    const Json& operator[](const char* k) const
    {
        static const Json none;
        auto it = obj.find(k);
        return it == obj.end() ? none : it->second;
    }
    const Json& operator[](size_t i) const
    {
        static const Json none;
        return i < arr.size() ? arr[i] : none;
    }
    int  Int(int def = 0) const { return kind == Num ? (int)num : def; }
    bool Has(const char* k) const { return obj.count(k) > 0; }

    static Json Parse(const char*& p)
    {
        Json j;
        while(*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t')
            p++;
        if(*p == '{')
        {
            j.kind = Obj;
            p++;
            while(*p && *p != '}')
            {
                Json key = Parse(p);
                while(*p == ' ' || *p == ':')
                    p++;
                j.obj[key.str] = Parse(p);
                while(*p == ' ' || *p == ',')
                    p++;
            }
            if(*p)
                p++;
        }
        else if(*p == '[')
        {
            j.kind = Arr;
            p++;
            while(*p && *p != ']')
            {
                j.arr.push_back(Parse(p));
                while(*p == ' ' || *p == ',')
                    p++;
            }
            if(*p)
                p++;
        }
        else if(*p == '"')
        {
            j.kind = Str;
            p++;
            while(*p && *p != '"')
            {
                if(*p == '\\' && p[1])
                    p++;
                j.str += *p++;
            }
            if(*p)
                p++;
        }
        else if(*p == '-' || (*p >= '0' && *p <= '9'))
        {
            j.kind = Num;
            char* end;
            j.num = strtod(p, &end);
            p     = end;
        }
        else if(*p) // true, false, null
        {
            j.kind = !strncmp(p, "true", 4) ? Num : Null;
            j.num  = j.kind == Num ? 1 : 0;
            while(*p && *p != ',' && *p != '}' && *p != ']')
                p++;
        }
        return j;
    }
};

// ------------------------------------------------------------------ the parameters
// Mirrors firmware/src/params.cpp: how a value shows on a page

struct Param
{
    int                      id = 0, min = 0, max = 0;
    std::string              unit;
    std::vector<std::string> names;
};

struct Link
{
    std::map<std::string, Param> params;
    std::map<std::string, int>   values;
    std::vector<std::string>     kits;
    int  rev[4] = {-1, -1, -1, -1};
    int  last_resets = 0;
    bool playing = false;
    bool answered = false; // the Rodeo's state has arrived: the splash can go
    int  pulses  = 0;
    double last_stream = 0, retry = 0, last_scope = 0, last_meters = 0;
    std::vector<unsigned char> sysex;
    bool in_sysex = false;
    unsigned char status = 0; // running status
    unsigned char data[2];
    int           ndata = 0;

#ifdef __linux__
    snd_rawmidi_t* in  = nullptr;
    snd_rawmidi_t* out = nullptr;

    // The first card whose name has "Groovebox" or "Rodeo" in it
    bool Open()
    {
        int card = -1;
        while(snd_card_next(&card) == 0 && card >= 0)
        {
            char* name = nullptr;
            if(snd_card_get_name(card, &name) < 0)
                continue;
            bool rodeo = strstr(name, "Groovebox") || strstr(name, "Rodeo");
            free(name);
            if(!rodeo)
                continue;
            char dev[32];
            snprintf(dev, sizeof dev, "hw:%d,0,0", card);
            if(snd_rawmidi_open(&in, &out, dev, SND_RAWMIDI_NONBLOCK) == 0)
            {
                // The hello is about 5 KB and arrives within a frame: ALSA's
                // default 4 KB input buffer overran and lost it
                snd_rawmidi_params_t* params;
                snd_rawmidi_params_alloca(&params);
                snd_rawmidi_params_current(in, params);
                snd_rawmidi_params_set_buffer_size(in, params, 64 * 1024);
                snd_rawmidi_params(in, params);
                return true;
            }
            in = out = nullptr;
        }
        return false;
    }
    void Close()
    {
        if(in)
            snd_rawmidi_close(in);
        if(out)
            snd_rawmidi_close(out);
        in = out = nullptr;
    }
    bool Write(const std::vector<unsigned char>& m)
    {
        return out && snd_rawmidi_write(out, m.data(), m.size()) == (ssize_t)m.size();
    }
    int Read(unsigned char* buf, int n)
    {
        if(!in)
            return 0;
        ssize_t got = snd_rawmidi_read(in, buf, n);
        if(got == -EAGAIN)
            return 0;
        return got < 0 ? -1 : (int)got;
    }
#else
    bool Open() { return false; }
    void Close() {}
    bool Write(const std::vector<unsigned char>&) { return false; }
    int  Read(unsigned char*, int) { return 0; }
#endif

    void Send(int cmd, std::initializer_list<int> data = {})
    {
        std::vector<unsigned char> m = {0xF0, 0x7D, 0x52, 0x44, 0x03, (unsigned char)cmd}; // protocol 3
        for(int d : data)
            m.push_back((unsigned char)(d & 0x7F));
        m.push_back(0xF7);
        if(!Write(m))
            Lost();
    }

    void Lost()
    {
        if(!model.live)
            return;
        Close();
        model.live    = false;
        model.playing = true;
        model.step    = -1;
        playing       = false;
        retry         = GetTime() + 2;
        OnLost();
    }
    void (*OnLost)() = nullptr;

    void SetParam(const char* key, int v)
    {
        auto it = params.find(key);
        if(it == params.end())
            return;
        int x = v - it->second.min;
        int id = it->second.id;
        Send(0x04, {(unsigned char)(id & 0x7F), (unsigned char)((id >> 7) & 0x7F), (unsigned char)(x & 0x7F),
                    (unsigned char)((x >> 7) & 0x7F)});
    }

    // ---- what comes in

    void Reply(const unsigned char* d, size_t n)
    {
        // d: from F0 to F7
        if(n < 7 || d[1] != 0x7D || d[2] != 0x52 || d[3] != 0x44 || d[4] != 0x03)
            return;
        int         cmd = d[5];
        if(getenv("DEBUG"))
            printf("reply %02x, %d bytes\n", cmd, (int)n);
        std::string body((const char*)d + 6, n - 7);
        const char* p = body.c_str();
        Json        j = Json::Parse(p);
        if(cmd == 0x41)
        {
            params.clear();
            for(const Json& x : j["params"].arr)
            {
                Param pr;
                pr.id   = x["id"].Int();
                pr.min  = x["min"].Int();
                pr.max  = x["max"].Int();
                pr.unit = x["unit"].str;
                for(const Json& n : x["names"].arr)
                    pr.names.push_back(n.str);
                params[x["key"].str] = pr;
            }
            if(getenv("DEBUG"))
                printf("hello: %d bytes, %d parameters\n", (int)n, (int)params.size());
            if(getenv("PLAYTEST")) // a bench check: play now, stop at exit
                Send(0x26, {1});
            if(getenv("VIEW")) // a bench check of a view: set on the Rodeo, put back at exit
                SetParam("view", atoi(getenv("VIEW")));
            Send(0x23);
            Send(0x03, {1});
            last_stream = GetTime();
            Send(0x02);
        }
        else if(cmd == 0x42)
        {
            for(auto& kv : j["p"].obj)
                values[kv.first] = kv.second.Int();
            if(getenv("DEBUG"))
                printf("state: %d bytes, %d values\n", (int)n, (int)values.size());
            int resets = j["resets"].Int();
            if(resets != last_resets) // to the journal: what the Rodeo's safety net has done
            {
                printf("the Rodeo has reset a voice's filter or the effects %d times\n", resets);
                fflush(stdout);
                last_resets = resets;
            }
            answered     = true;
            model.bpm    = values.count("tempo") ? values["tempo"] : model.bpm;
            model.track  = values.count("track") ? values["track"] : model.track;
            model.page   = values.count("page") ? values["page"] : model.page;
            if(values.count("view")) // an older firmware has no view: the screen keeps its own
                model.view = values["view"];
            model.chord  = values.count("chords.chord") ? values["chords.chord"] : model.chord;
            model.main   = values.count("main") && values["main"] == 1; // an older firmware has no Main page
            model.mixer  = values.count("main") && values["main"] == 2; // or mixer
            model.strip  = values.count("strip") ? values["strip"] : 0;
            model.meter  = values.count("meter") ? values["meter"] : 0;
            model.bars   = values.count("bars") ? values["bars"] : 4; // a firmware without it: four
            model.hdmi   = values.count("hdmi") ? values["hdmi"] : -1;
            model.rec    = j["rec"].Int() != 0;
            model.cursor = j["cur"].Int(-1);
            model.lane   = j["lane"].Int();
            model.pitch  = j["pitch"].Int(model.pitch);
            model.mute   = j["mute"].Int();
            static const char* tracks[4] = {"drums", "bass", "lead", "chords"};
            for(int t = 0; t < 4; t++)
            {
                std::string k = std::string(tracks[t]) + ".level";
                if(values.count(k))
                    model.levels[t] = values[k] / 1000.f;
            }
            if(values.count("master"))
                model.master = values["master"] / 1000.f;
            for(int s = 0; s < 8; s++) // the mixer's: the inputs, then the tracks
            {
                std::string k = s < 4 ? "in" + std::to_string(s + 1) : tracks[s - 4];
                Strip&      m = model.strips[s];
                m.level       = values.count(k + ".level") ? values[k + ".level"] / 1000.f : 0.f;
                m.pan         = values.count(k + ".pan") ? values[k + ".pan"] / 100.f : 0.f;
                m.send        = values.count(k + ".send") ? values[k + ".send"] / 1000.f : 0.f;
                m.mute        = s < 4 ? values.count(k + ".mute") && values[k + ".mute"] : (model.mute >> (s - 4)) & 1;
            }
            model.kit    = j["kit"].str;
            if(j.Has("pat"))
                for(int t = 0; t < 4; t++)
                {
                    int pat = j["pat"][t].Int(), r = j["rev"][t].Int();
                    if(pat != model.pat[t] || r != rev[t])
                        Send(0x20, {t, pat});
                    model.pat[t] = pat;
                    rev[t]       = r;
                }
            for(int t = 0; t < 4; t++) // an older firmware sends none: its patterns start together
                model.from[t] = j.Has("from") ? j["from"][t].Int() : 0;
            if(j.Has("next"))
                for(int t = 0; t < 4; t++)
                    model.next[t] = j["next"][t].Int(-1);
            if(!j["play"].Int() && playing)
            {
                playing       = false;
                model.playing = false;
                model.step    = -1;
            }
        }
        else if(cmd == 0x60 || cmd == 0x61 || cmd == 0x62)
        {
            int t = j["t"].Int(), n = j["n"].Int();
            if(t >= 0 && t < 4 && n == model.pat[t])
            {
                Pattern& pt = model.steps[t];
                pt.len      = std::min(MAXSTEPS, std::max(1, j["len"].Int(16)));
                for(int i = 0; i < MAXSTEPS; i++) // all of them, whatever the length (an older firmware sends 16)
                {
                    const Json& s = j["s"][i];
                    pt.s[i]       = {s[(size_t)0].Int(), s[1].Int(100), s[2].Int(4), s[3].Int(), {0, 0}, {}};
                    if(t != 0 && s.arr.size() > 4) // two more notes, then the three notes' velocities and gates
                                                   // (a bass or lead step only with notes for its arpeggiator)
                    {
                        pt.s[i].more[0] = s[4].Int(), pt.s[i].more[1] = s[5].Int();
                        for(int k = 0; k < 3; k++)
                            pt.s[i].vels[k] = s[6 + k].Int(), pt.s[i].gates[k] = s[9 + k].Int();
                    }
                    else if(t == 0) // the eight lanes' velocities, then their gates
                        for(int k = 0; k < 8; k++)
                            pt.s[i].vels[k] = s[4 + k].Int(), pt.s[i].gates[k] = s[12 + k].Int();
                }
            }
        }
        else if(cmd == 0x63)
        {
            kits.clear();
            for(const Json& k : j["kits"].arr)
                kits.push_back(k.str);
        }
        else if(cmd == 0x6B) // the meters: the highest level on each strip since the last ask
        {
            for(int s = 0; s < 4; s++)
            {
                model.Meter(s, j["in"][s].Int() / 1000.f);
                model.Meter(4 + s, j["tr"][s].Int() / 1000.f);
            }
            for(int s = 0; s < 2; s++)
                model.Meter(8 + s, j["out"][s].Int() / 1000.f);
        }
        else if(cmd == 0x67) // the scope: the selected track's own output
        {
            model.scope.clear();
            for(const Json& v : j["s"].arr)
                model.scope.push_back(v.Int());
            model.scope_track = j["t"].Int(-1);
            model.scope_at    = GetTime();
            if(j.Has("lp")) // the selected track's LFO, as it really is
            {
                float lp = j["lp"].Int() / 1000.f, lv = j["lv"].Int() / 1000.f;
                if(model.lfo_track == model.scope_track && lp < model.lfo_phase - 0.3f)
                {
                    // a cycle ended: keep its level, the last three
                    model.lfo_hist.push_back(model.lfo_value);
                    if(model.lfo_hist.size() > 3)
                        model.lfo_hist.erase(model.lfo_hist.begin());
                }
                model.lfo_phase = lp, model.lfo_value = lv, model.lfo_at = GetTime();
                model.lfo_track = model.scope_track;
            }
        }
    }

    void Byte(unsigned char b)
    {
        if(b >= 0xF8) // real time, anywhere
        {
            if(b == 0xF8)
            {
                if(playing)
                {
                    if(pulses % 6 == 0)
                        model.step = pulses / 6;
                    pulses++;
                }
            }
            else if(b == 0xFA || b == 0xFB)
            {
                playing = model.playing = true;
                pulses     = 0;
                model.step = -1;
            }
            else if(b == 0xFC)
            {
                playing = model.playing = false;
                model.step = -1;
            }
            return;
        }
        if(b == 0xF0)
        {
            in_sysex = true;
            sysex.assign(1, b);
            return;
        }
        if(in_sysex)
        {
            sysex.push_back(b);
            if(b == 0xF7)
            {
                in_sysex = false;
                Reply(sysex.data(), sysex.size());
            }
            else if(b & 0x80) // a status byte cuts a broken message short
                in_sysex = false;
            else if(sysex.size() > 65536)
                in_sysex = false;
            if(!in_sysex && b != 0xF7 && getenv("DEBUG"))
                printf("sysex cut short at %d bytes by %02x\n", (int)sysex.size(), b);
            if(in_sysex || b == 0xF7 || !(b & 0x80))
                return;
        }
        if(b & 0x80)
        {
            status = b;
            ndata  = 0;
            return;
        }
        if(!status)
            return;
        data[ndata++] = b;
        int need = (status & 0xF0) == 0xC0 || (status & 0xF0) == 0xD0 ? 1 : 2;
        if(ndata < need)
            return;
        ndata = 0;
        int ch = status & 0x0F;
        if((status & 0xF0) == 0x90 && data[1] > 0 && ch < 4)
            Hit(ch, data[0], data[1] / 127.f);
    }

    // ---- once a frame

    void Tick()
    {
        double now = GetTime();
        if(!model.live)
        {
            if(now < retry)
                return;
            retry = now + 2;
            if(!Open())
                return;
            model.live    = true;
            model.playing = false;
            model.step    = -1;
            playing       = false;
            for(int& r : rev)
                r = -1;
            Send(0x01);
            return;
        }
        unsigned char buf[1024];
        for(;;)
        {
            int n = Read(buf, sizeof buf);
            if(n < 0)
            {
                Lost();
                return;
            }
            if(n == 0)
                break;
            for(int i = 0; i < n; i++)
                Byte(buf[i]);
        }
        if(now - last_stream > 2) // a stream lasts 5 s from the last ask
        {
            Send(0x03, {1});
            if(params.empty())
                Send(0x01); // the first hello went unanswered: ask again
            last_stream = now;
        }
        Page();
        // the scope, about 15 times a second, while a page that draws a waveform is up
        if((model.page_title == "OSC" || model.page_title == "OSC 2" || model.page_title == "KIT"
            || model.page_title == "LFO")
           && now - last_scope > 0.066)
        {
            Send(0x27);
            last_scope = now;
        }
        if(model.mixer && now - last_meters > 0.05)
        {
            Send(0x2B);
            last_meters = now;
        }
    }

    // The selected track's page, from the values
    void Page()
    {
        // firmware/src/params.cpp's pages
        static const char* drums[6][5] = {{"KIT", "kit", "tune", "decay", "level"},
                                          {"FILTER", "cutoff", "resonance", "env", "drive"},
                                          {"FILTER ENV", "fattack", "fdecay", "fsustain", "frelease"},
                                          {"LFO", "lfodest", "lfoshape", "lforate", "lfodepth"},
                                          {"FX", "fxtype", "fxa", "fxb", "fxmix"},
                                          {"MIX", "level", "pan", "send", "fxtime"}};
        // OSC 2 on bass and lead only
        static const char* synth[9][5] = {{"ENVELOPE", "attack", "decay", "sustain", "release"},
                                          {"FILTER", "cutoff", "resonance", "env", "drive"},
                                          {"FILTER ENV", "fattack", "fdecay", "fsustain", "frelease"},
                                          {"OSC", "shape", "detune", "octave", "glide"},
                                          {"OSC 2", "osc2", "osc2pitch", "osc2fine", "osc2level"},
                                          {"ARP", "arpmode", "arprate", "arpoctaves", "arpgate"},
                                          {"LFO", "lfodest", "lfoshape", "lforate", "lfodepth"},
                                          {"FX", "fxtype", "fxa", "fxb", "fxmix"},
                                          {"MIX", "level", "pan", "send", "fxtime"}};
        static const char* names[4]    = {"drums", "bass", "lead", "chords"};
        if(model.mixer) // drawn from the strips (DrawMixerPanel)
        {
            static const char* mixer[3] = {"LEVEL", "PAN", "SEND"};
            model.page_title            = mixer[model.page >= 0 && model.page < 3 ? model.page : 0];
            return;
        }
        if(model.main) // the globals' pages: firmware/src/params.h
        {
            static const char* main[3][5] = {{"PLAY", "tempo", "swing", "meter", "bars"},
                                             {"SETUP", "master", "fx", "sync", "trsout"},
                                             {"OUTPUT", "hdmi", "", "", ""}};
            int pg           = model.page >= 0 && model.page < 3 ? model.page : 0;
            model.page_title = main[pg][0];
            for(int k = 0; k < 4; k++)
            {
                std::string key = main[pg][k + 1];
                if(key.empty()) // no slider here
                {
                    model.items[k] = Item();
                    model.items[k].norm = -1;
                    continue;
                }
                int         v   = values.count(key) ? values[key] : 0;
                Item&       it  = model.items[k];
                it.name         = key == "fx" ? "SEND FX" : Label(key);
                it.value        = v;
                it.norm         = Norm(key, key, v);
                it.text         = Show(key, v);
            }
            return;
        }
        int t = model.track, pages = t == 0 ? 6 : t == 3 ? 8 : 9, pg = model.page < pages ? model.page : pages - 1;
        const char* const* row = t == 0 ? drums[pg] : synth[t == 3 && pg >= 4 ? pg + 1 : pg];
        model.page_title       = row[0];
        for(int k = 0; k < 4; k++)
        {
            std::string n = row[k + 1];
            if(t == 3 && pg == 3 && k == 3)
                n = "chord";
            std::string key = n == "fxtime" ? n : std::string(names[t]) + "." + n; // fxtime is shared
            int         v   = values.count(key) ? values[key] : 0;
            Item&       it  = model.items[k];
            it.name         = Label(n);
            bool delay      = values[std::string(names[t]) + ".fxtype"] == 1; // insert.h
            if(n == "fxa")
                it.name = delay ? "TIME" : "RATE";
            if(n == "fxb")
                it.name = delay ? "FEEDBK" : "DEPTH";
            it.value        = v;
            it.norm = Norm(key, n, v);
            it.text = Show(key, v);
        }
    }

    static std::string Label(const std::string& n)
    {
        if(n == "resonance")
            return "RES";
        if(n == "fxtype")
            return "TYPE";
        if(n == "fxmix")
            return "MIX";
        if(n == "fxtime")
            return "SIZE";
        if(n == "osc2")
            return "SHAPE";
        if(n == "trsout")
            return "MIDI OUT";
        if(n == "fattack" || n == "fdecay" || n == "fsustain" || n == "frelease") // fattack: ATTACK
        {
            std::string s = n.substr(1);
            for(char& c : s)
                c = (char)toupper(c);
            return s;
        }
        if(n.rfind("osc2", 0) == 0) // osc2pitch: PITCH
        {
            std::string s = n.substr(4);
            for(char& c : s)
                c = (char)toupper(c);
            return s;
        }
        std::string s = n.rfind("lfo", 0) == 0 || n.rfind("arp", 0) == 0 ? n.substr(3) : n; // lfodest: DEST
        for(char& c : s)
            c = (char)toupper(c);
        return s;
    }

    // firmware/src/lfo.cpp: a cycle's length in beats at rate position r
    static float LfoBeats(int r)
    {
        static const float kBeats[11] = {0.125f, 1 / 6.f, 0.25f, 1 / 3.f, 0.5f, 1, 2, 4, 8, 16, 32};
        r = r < 0 ? 0 : r > 1000 ? 1000 : r;
        int i = r / 100;
        return i >= 10 ? kBeats[10] : kBeats[i] * powf(kBeats[i + 1] / kBeats[i], (r % 100) / 100.f);
    }

    float Norm(const std::string& key, const std::string& name, int v)
    {
        auto it = params.find(key);
        if(it == params.end())
            return 0;
        const Param& p = it->second;
        if(name == "attack" || name == "decay" || name == "release" || name == "glide" || name == "fattack"
           || name == "fdecay" || name == "frelease")
        {
            float lo = (float)std::max(1, p.min), hi = (float)std::max(p.min + 1, p.max);
            return Clamp01(logf(std::max(lo, (float)v) / lo) / logf(hi / lo));
        }
        return p.max > p.min ? Clamp01((float)(v - p.min) / (p.max - p.min)) : 0;
    }

    std::string Show(const std::string& key, int v)
    {
        auto it = params.find(key);
        if(it == params.end())
            return "";
        const Param& p = it->second;
        std::string  s;
        if(key.size() > 4 && key.compare(key.size() - 4, 4, ".pan") == 0)
            return v == 0 ? "C" : v < 0 ? "L" + std::to_string(-v) : "R" + std::to_string(v);
        if(key.size() > 8 && key.compare(key.size() - 8, 8, ".arpgate") == 0)
            return v > 100 ? "LEGATO" : std::to_string(v) + "%";
        if(key.size() > 10 && key.compare(key.size() - 10, 10, ".osc2pitch") == 0)
            return (v > 0 ? "+" : "") + std::to_string(v) + " ST";
        if(key.size() > 9 && key.compare(key.size() - 9, 9, ".osc2fine") == 0)
            return (v > 0 ? "+" : "") + std::to_string(v);
        if(key.size() > 4 && key.compare(key.size() - 4, 4, ".fxa") == 0)
        {
            // the delay's time (as the LFO's rate), or the rate in Hz (insert.cpp's RateHz)
            static const char* kNames[11] = {"1/32", "1/16T", "1/16", "1/8T", "1/8", "1/4", "1/2", "1 BAR", "2 BARS", "4 BARS", "8 BARS"};
            std::string type = key.substr(0, key.size() - 4) + ".fxtype";
            char buf[16];
            if(values[type] == 1)
            {
                if(v % 100 == 0 && v >= 0 && v <= 1000)
                    return kNames[v / 100];
                snprintf(buf, sizeof buf, "%dMS", (int)lroundf(LfoBeats(v) * 60000.f / model.bpm));
            }
            else
                snprintf(buf, sizeof buf, "%.2fHZ", 0.05f * powf(100.f, std::max(0, std::min(1000, v)) / 1000.f));
            return buf;
        }
        if(key.size() > 8 && key.compare(key.size() - 8, 8, ".lforate") == 0)
        {
            // a division by name, between them Hz at the tempo
            static const char* kNames[11] = {"1/32", "1/16T", "1/16", "1/8T", "1/8", "1/4", "1/2", "1 BAR", "2 BARS", "4 BARS", "8 BARS"};
            if(v % 100 == 0 && v >= 0 && v <= 1000)
                return kNames[v / 100];
            char hz[16];
            snprintf(hz, sizeof hz, "%.2fHZ", model.bpm / 60.f / LfoBeats(v));
            return hz;
        }
        if(key == "drums.kit")
            s = v >= 0 && v < (int)kits.size() ? kits[v] : model.kit;
        else if(!p.names.empty())
            s = v - p.min >= 0 && v - p.min < (int)p.names.size() ? p.names[v - p.min] : "";
        else if(p.unit == "u2030") // per mille: the firmware's "\u2030", unescaped as above
            return std::to_string((int)lroundf(v / 10.f));
        else
            return std::to_string(v);
        for(char& c : s)
            c = (char)toupper(c);
        return s.substr(0, 6);
    }

    void Key(int key)
    {
        if(key == KEY_SPACE)
            Send(0x26, {model.playing ? 0 : 1});
        else if(key >= KEY_ONE && key <= KEY_FOUR)
        {
            SetParam("main", 0);
            SetParam("track", key - KEY_ONE);
        }
        else if(key == KEY_FIVE)
            SetParam("main", 1);
        else if(key == KEY_SIX)
            SetParam("main", 2);
        else if(key == KEY_TAB)
            SetParam("page", (model.page + 1) % (model.main || model.mixer ? 3 : Pages(model.track)));
        else if(key == KEY_R)
            Send(0x26, {model.rec ? 2 : 3});
        else if(key == KEY_V)
            SetParam("view", model.view ? 0 : 1);
    }
} link_;
