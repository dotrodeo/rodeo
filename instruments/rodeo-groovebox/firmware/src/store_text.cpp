// The saved file's text: store::Format() and store::Parse(). No card here, so
// the host tests run it (tests/render_test.cpp). See store.h.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "params.h"
#include "store.h"

namespace store
{
namespace
{
int TrackByName(const char* name)
{
    for(int t = 0; t < seq::kTracks; t++)
        if(!strcmp(name, seq::TrackName(t)))
            return t;
    return -1;
}

// One line, at most n bytes, from s into line; returns where the next starts
char* NextLine(char* s, char* line, size_t n)
{
    size_t k = 0;
    while(*s && *s != '\n')
    {
        if(k + 1 < n && *s != '\r')
            line[k++] = *s;
        s++;
    }
    line[k] = 0;
    return *s ? s + 1 : s;
}

int Clamp(int x, int lo, int hi)
{
    return x < lo ? lo : x > hi ? hi : x;
}

void ReadPattern(char* rest, seq::Sequencer& s)
{
    char* save = nullptr;
    char* tok  = strtok_r(rest, " ", &save);
    int   t    = tok ? TrackByName(tok) : -1;
    tok        = strtok_r(nullptr, " ", &save);
    int pat    = tok ? atoi(tok) - 1 : -1;
    tok        = strtok_r(nullptr, " ", &save);
    int len    = tok ? atoi(tok) : 0;
    if(t < 0 || pat < 0 || pat >= seq::kPatterns || len < 1 || len > seq::kSteps)
        return;
    static seq::Pattern p; // off the stack: big once patterns are long
    p     = seq::Pattern();
    p.len = (uint8_t)len;
    for(int i = 0; i < seq::kSteps; i++)
    {
        tok = strtok_r(nullptr, " ", &save);
        if(!tok)
            break;
        int n = 0, v = 100, g = seq::kGateDefault, f = 0, m0 = 0, m1 = 0, x[8] = {}, y[8] = {};
        int got;
        if(t == seq::kDrums) // then the lanes' velocities, then their gates
            got = sscanf(tok, "%d:%d:%d:%d:%d:%d:%d:%d:%d:%d:%d:%d:%d:%d:%d:%d:%d:%d:%d:%d", &n, &v, &g, &f,
                         &x[0], &x[1], &x[2], &x[3], &x[4], &x[5], &x[6], &x[7], &y[0], &y[1], &y[2], &y[3],
                         &y[4], &y[5], &y[6], &y[7]);
        else // a synth track: two more notes, then three velocities and three gates (bass and
             // lead only when the step has more notes, for the arpeggiator)
            got = sscanf(tok, "%d:%d:%d:%d:%d:%d:%d:%d:%d:%d:%d:%d", &n, &v, &g, &f, &m0, &m1, &x[0], &x[1],
                         &x[2], &y[0], &y[1], &y[2]);
        for(int k = 0; k < seq::kLanes; k++)
        {
            p.s[i].vels[k]  = (uint8_t)(x[k] > 0 && x[k] < 128 ? x[k] : 0);
            p.s[i].gates[k] = (uint16_t)(y[k] > 0 && y[k] <= seq::kGateMax ? y[k] : 0);
        }
        if(t == seq::kChords && n > 0 && got <= 4)
        {
            // Before 2026-12-01 a chord step was a root, played as the track's
            // shape: it becomes the shape's notes
            int notes[seq::kChordMax] = {};
            int k = seq::ChordNotes(params::Get(params::Id(seq::kChords, params::kChord)), n, notes);
            n = notes[0], m0 = k > 1 ? notes[1] : 0, m1 = k > 2 ? notes[2] : 0;
        }
        p.s[i].more[0] = (uint8_t)(t != seq::kDrums && m0 > 0 && m0 < 128 ? m0 : 0);
        p.s[i].more[1] = (uint8_t)(t != seq::kDrums && m1 > 0 && m1 < 128 ? m1 : 0);
        p.s[i].note    = (uint8_t)Clamp(n, 0, 255);
        p.s[i].vel     = (uint8_t)Clamp(v, 1, 127);
        p.s[i].gate    = (uint16_t)Clamp(g, 1, seq::kGateMax);
        p.s[i].flags   = (uint8_t)(f & (seq::kAccent | seq::kTie));
    }
    s.Load(t, pat, p);
}
} // namespace

size_t Format(char* buf, size_t cap, const seq::Sequencer& s)
{
    size_t n   = 0;
    auto   add = [&](const char* fmt, auto... args) {
        if(n < cap)
            n += snprintf(buf + n, cap - n, fmt, args...);
    };
    add("%s", "# rodeo-groovebox\n");
    for(int i = 0; i < params::Count(); i++)
    {
        const rodeo::HostParam& p = params::Table()[i];
        if(params::Navigation(p.id))
            continue; // where the panel and the screen are isn't part of the song
        add("%s %d\n", p.key, params::Get(p.id));
    }
    for(int t = 0; t < seq::kTracks; t++)
        for(int k = 0; k < seq::kPatterns; k++)
        {
            const seq::Pattern& p = s.Get(t, k);
            add("pattern %s %d %d", seq::TrackName(t), k + 1, p.len);
            for(const seq::Step& st : p.s)
            {
                bool gates = false; // a note's own gates only when there are some
                for(uint16_t g : st.gates)
                    gates |= g != 0;
                if(st.note == 0)
                    add("%s", " 0");
                else if(t == seq::kChords || (t != seq::kDrums && (st.more[0] || st.more[1])))
                {
                    add(" %d:%d:%d:%d:%d:%d:%d:%d:%d", st.note, st.vel, st.gate, st.flags, st.more[0], st.more[1],
                        st.vels[0], st.vels[1], st.vels[2]);
                    if(gates)
                        add(":%d:%d:%d", st.gates[0], st.gates[1], st.gates[2]);
                }
                else if(t == seq::kDrums)
                {
                    add(" %d:%d:%d:%d:%d:%d:%d:%d:%d:%d:%d:%d", st.note, st.vel, st.gate, st.flags, st.vels[0],
                        st.vels[1], st.vels[2], st.vels[3], st.vels[4], st.vels[5], st.vels[6], st.vels[7]);
                    if(gates)
                        add(":%d:%d:%d:%d:%d:%d:%d:%d", st.gates[0], st.gates[1], st.gates[2], st.gates[3],
                            st.gates[4], st.gates[5], st.gates[6], st.gates[7]);
                }
                else
                    add(" %d:%d:%d:%d", st.note, st.vel, st.gate, st.flags);
            }
            add("%s", "\n");
        }
    add("play %d %d %d %d\n", s.PatternOf(0) + 1, s.PatternOf(1) + 1, s.PatternOf(2) + 1, s.PatternOf(3) + 1);
    int mute = 0;
    for(int t = 0; t < seq::kTracks; t++)
        mute |= s.Muted(t) << t;
    add("mute %d\n", mute);
    return n < cap ? n : 0;
}

void Parse(char* text, seq::Sequencer& s)
{
    for(int t = 0; t < seq::kTracks; t++) // what the file leaves out is empty
        for(int k = 0; k < seq::kPatterns; k++)
            s.Load(t, k, seq::Pattern());
    for(int t = 0; t < seq::kTracks; t++)
        s.SetMute(t, false);
    static char line[8192]; // a pattern of 64 drum steps, each with its gates
    char*       at = text;
    while(*at)
    {
        at = NextLine(at, line, sizeof line);
        if(line[0] == '#' || line[0] == 0)
            continue;
        char* space = strchr(line, ' ');
        if(!space)
            continue;
        *space = 0;
        if(!strcmp(line, "pattern"))
        {
            ReadPattern(space + 1, s);
            continue;
        }
        if(!strcmp(line, "play"))
        {
            int p[seq::kTracks] = {};
            if(sscanf(space + 1, "%d %d %d %d", &p[0], &p[1], &p[2], &p[3]) == seq::kTracks)
                for(int t = 0; t < seq::kTracks; t++)
                    s.Select(t, Clamp(p[t] - 1, 0, seq::kPatterns - 1));
            continue;
        }
        if(!strcmp(line, "mute"))
        {
            int m = atoi(space + 1);
            for(int t = 0; t < seq::kTracks; t++)
                s.SetMute(t, (m >> t) & 1);
            continue;
        }
        for(int i = 0; i < params::Count(); i++)
            if(!strcmp(line, params::Table()[i].key))
            {
                int v = atoi(space + 1);
                // Saved before the rate went continuous (2026-12-02): a division's
                // index, 0..10, where now each is 100 apart
                if(strstr(line, ".lforate") && v <= 10)
                    v *= 100;
                params::Set(params::Table()[i].id, v);
                break;
            }
    }
}
} // namespace store
