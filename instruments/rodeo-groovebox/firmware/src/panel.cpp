// The panel. See panel.h. Finding the banks and reading them is rodeo-phone's.
#include "panel.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include "daisy_seed.h"
#include "params.h"

namespace panel
{
namespace
{
constexpr int kBanks = 2;
int           pot_bank[kBanks] = {-1, -1}, enc_bank[kBanks] = {-1, -1};
char          said[128];
Hooks         hooks;
Cursor        cur;

// A pot sets its parameter only once it has moved this far from where it last
// did (or from where it was when its page came up)
constexpr float kMove = 0.004f;
float           last[4 * kBanks];
int             shown_track = -1, shown_page = -1; // the page the pots were last on

struct Encoder
{
    bool     was_down = false;
    bool     turned   = false; // while held
    bool     long_done = false;
    uint32_t down_at  = 0;
};
Encoder enc[4 * kBanks];
constexpr uint32_t kLongMs = 1000;

uint32_t audition_off = 0;
int      audition_track = -1;
int      audition[8], n_audition = 0;

void Release()
{
    if(audition_track >= 0 && hooks.key_off)
        for(int i = 0; i < n_audition; i++)
            hooks.key_off(audition_track, audition[i]);
    audition_track = -1;
    n_audition     = 0;
}

bool Roll()
{
    return params::Get(params::kView) == 1;
}

int Wrap(int x, int n)
{
    return ((x % n) + n) % n;
}

int Clamp(int x, int lo, int hi)
{
    return x < lo ? lo : x > hi ? hi : x;
}

void Find(rodeo::SatChain& chain)
{
    int pots = 0, encs = 0;
    pot_bank[0] = pot_bank[1] = enc_bank[0] = enc_bank[1] = -1;
    for(int i = 0; i < chain.Satellites(); i++)
    {
        uint8_t kind = chain.Satellite(i).kind;
        if(kind == SAT_KIND_POT_BANK_4 && pots < kBanks)
            pot_bank[pots++] = i;
        if(kind == SAT_KIND_ENC_BANK_4 && encs < kBanks)
            enc_bank[encs++] = i;
    }
    for(auto& l : last)
        l = -1.f;
}

int Track()
{
    return params::Get(params::kTrack);
}

void SetParam(int id, int v)
{
    params::Set(id, v);
    params::Describe(id, said, sizeof said);
}

// The step under the cursor, in the pattern the track is playing
seq::Step StepAt(const seq::Sequencer& s, int t)
{
    return s.Get(t, s.PatternOf(t)).s[cur.step];
}

void PutStep(seq::Sequencer& s, int t, const seq::Step& st)
{
    s.SetStep(t, s.PatternOf(t), cur.step, st);
}

void SayStep(const seq::Sequencer& s, int t)
{
    seq::Step st = StepAt(s, t);
    if(t == seq::kDrums)
        snprintf(said, sizeof said, "step %d, lane %d: %s, velocity %d%s", cur.step + 1,
                 cur.lane + 1, st.note & (1 << cur.lane) ? "on" : "off", st.vel,
                 st.flags & seq::kAccent ? ", accent" : "");
    else if(st.note == 0)
        snprintf(said, sizeof said, "step %d: off", cur.step + 1);
    else if(t == seq::kChords || st.more[0]) // a chord, or notes for the arpeggiator
    {
        int  notes[8], n = seq::StepNotes(t, st, notes);
        char names[32] = "";
        for(int i = 0; i < n; i++)
            snprintf(names + strlen(names), sizeof names - strlen(names), "%s%s", i ? " " : "", NoteName(notes[i]));
        char gate[24];
        seq::GateName(st.gate, gate, sizeof gate);
        snprintf(said, sizeof said, "step %d: %s, velocity %d, gate %s%s%s", cur.step + 1, names, st.vel,
                 gate, st.flags & seq::kAccent ? ", accent" : "", st.flags & seq::kTie ? ", tie" : "");
    }
    else
    {
        char gate[24];
        seq::GateName(st.gate, gate, sizeof gate);
        snprintf(said, sizeof said, "step %d: %s, velocity %d, gate %s%s%s", cur.step + 1,
                 NoteName(st.note), st.vel, gate, st.flags & seq::kAccent ? ", accent" : "",
                 st.flags & seq::kTie ? ", tie" : "");
    }
}

const char* NudgeWhyNot(const seq::Sequencer& s, int t, int value, int to)
{
    static char why[48];
    if(!s.NoteAt(t, s.PatternOf(t), cur.step, value, nullptr, nullptr))
        return "no note at the cursor";
    snprintf(why, sizeof why, "step %d has %d notes already", to + 1, seq::kChordMax);
    return why;
}

// Clearing a pattern (E3 held), and taking it back (held again, on it still empty)
struct
{
    seq::Pattern p;
    int          track = -1, pattern = -1;
} cleared;

bool Empty(const seq::Pattern& p)
{
    for(const seq::Step& st : p.s)
        if(st.note)
            return false;
    return true;
}

void ClearOrUndo(seq::Sequencer& s)
{
    int t = Track(), pat = s.PatternOf(t);
    const seq::Pattern& p = s.Get(t, pat);
    if(Empty(p))
    {
        if(cleared.track == t && cleared.pattern == pat)
        {
            s.Load(t, pat, cleared.p);
            cleared.track = -1;
            snprintf(said, sizeof said, "%s: pattern %d back", seq::TrackName(t), pat + 1);
        }
        else
            snprintf(said, sizeof said, "%s: pattern %d is empty", seq::TrackName(t), pat + 1);
        return;
    }
    cleared.p       = p;
    cleared.track   = t;
    cleared.pattern = pat;
    s.Clear(t, pat);
    snprintf(said, sizeof said, "%s: pattern %d cleared (hold again to undo)", seq::TrackName(t), pat + 1);
}

bool Mixer()
{
    return params::Get(params::kMain) == params::kOnMixer;
}

void Pot(int k, float x)
{
    // pot bank 2 is the tracks' levels, but in the mixer whatever its page is
    int id = k < 4 ? params::SliderNow(k)
                   : params::StripParam(params::kTrackStrip + k - 4, Mixer() ? params::Get(params::kPage) : 0);
    if(id >= 0)
        SetParam(id, params::FromPot(id, x));
}

const char* StripName(int strip)
{
    return params::Find(params::kStrip)->names[strip];
}

// Encoder bank 2 in the mixer: the strip, its level, pan and send
void TurnMixer(int e, int steps, bool held)
{
    int strip = params::Get(params::kStrip);
    if(e == 4)
    {
        SetParam(params::kStrip, Wrap(strip + steps, params::kStrips));
        return;
    }
    int id = params::StripParam(strip, e - 5);
    if(id < 0)
    {
        snprintf(said, sizeof said, "the master has only a level");
        return;
    }
    int click = e == 6 ? 5 : 20; // pan's -100..100; the others' 0..1000. Held, finer
    SetParam(id, params::Get(id) + steps * (held ? click / 5 : click));
}

void TapMixer(int e, seq::Sequencer& s)
{
    int strip = params::Get(params::kStrip), t = strip - params::kTrackStrip;
    if(e == 4)
    {
        if(strip < params::kTrackStrip)
        {
            int id = params::InputId(strip, params::kInMute);
            SetParam(id, !params::Get(id));
        }
        else if(strip < params::kMasterStrip)
        {
            s.SetMute(t, !s.Muted(t));
            snprintf(said, sizeof said, "%s: %s", StripName(strip), s.Muted(t) ? "muted" : "playing");
        }
    }
    else if(e == 6 || e == 7) // the pan to the middle, the send to none
    {
        int id = params::StripParam(strip, e - 5);
        if(id >= 0)
            SetParam(id, 0);
    }
}

void Turn(int e, int steps, bool held, seq::Sequencer& s)
{
    int t = Track();
    if(e >= 4 && Mixer())
        return TurnMixer(e, steps, held);
    switch(e)
    {
        case 0: // track, and past the last the Main page, then the mixer
        {
            int place = params::Get(params::kMain);
            int at    = place ? seq::kTracks + place - 1 : t;
            at        = Wrap(at + steps, seq::kTracks + 2);
            if(at >= seq::kTracks)
            {
                place = at - seq::kTracks + 1;
                SetParam(params::kMain, place);
                snprintf(said, sizeof said, "%s", place == params::kOnMixer ? "mixer" : "main");
                break;
            }
            params::Set(params::kMain, 0);
            SetParam(params::kTrack, at);
            cur.step = Clamp(cur.step, 0, s.Get(Track(), s.PatternOf(Track())).len - 1);
            break;
        }
        case 1: // tempo; held, swing
            if(held)
                SetParam(params::kSwing, params::Get(params::kSwing) + 5 * steps);
            else
                SetParam(params::kTempo, params::Get(params::kTempo) + steps);
            break;
        case 2: // pattern, at the next bar; held, its length
        {
            if(held)
            {
                int len = Clamp(s.Get(t, s.PatternOf(t)).len + steps, 1, seq::kSteps);
                s.SetLength(t, s.PatternOf(t), len);
                cur.step = Clamp(cur.step, 0, len - 1);
                snprintf(said, sizeof said, "%s: %d steps", seq::TrackName(t), len);
                break;
            }
            int now  = s.Queued(t) >= 0 ? s.Queued(t) : s.PatternOf(t);
            int next = Clamp(now + steps, 0, seq::kPatterns - 1);
            s.Select(t, next);
            snprintf(said, sizeof said, "%s: pattern %d%s", seq::TrackName(t), next + 1,
                     s.Playing() && s.Queued(t) >= 0 ? " at the next bar" : "");
            break;
        }
        case 3: // page; held, the screen's view
            if(held)
            {
                SetParam(params::kView, Wrap(params::Get(params::kView) + steps, 2));
                break;
            }
            SetParam(params::kPage, Wrap(params::Get(params::kPage) + steps, params::PagesNow()));
            snprintf(said, sizeof said, "%s: %s", Mixer() ? "mixer" : params::Get(params::kMain) ? "main" : seq::TrackName(t),
                     params::PageNow());
            break;
        case 4: // the cursor; held, nudge: the note at the cursor (the roll) or the step, earlier or later
        {
            int len = s.Get(t, s.PatternOf(t)).len;
            if(held)
            {
                int pat = s.PatternOf(t);
                if(Roll())
                {
                    int value = t == seq::kDrums ? cur.lane : cur.note[t], to = cur.step, tv = value;
                    if(!s.Nudge(t, pat, cur.step, value, steps, 0, &to, &tv))
                    {
                        snprintf(said, sizeof said, "%s", NudgeWhyNot(s, t, value, to));
                        break;
                    }
                    cur.step = to;
                }
                else
                    cur.step = s.MoveStep(t, pat, cur.step, steps);
                SayStep(s, t);
            }
            else
            {
                cur.step = Wrap(cur.step + steps, len);
                SayStep(s, t);
            }
            break;
        }
        case 5: // the steps: the note (drums: the lane); the roll: the cursor's row. Held, by octaves
        {
            if(t == seq::kDrums)
            {
                if(Roll() && held) // nudge: the hit to another lane
                {
                    int to = cur.step, tv = cur.lane;
                    if(!s.Nudge(t, s.PatternOf(t), cur.step, cur.lane, 0, steps, &to, &tv))
                    {
                        snprintf(said, sizeof said, "no hit at the cursor");
                        break;
                    }
                    cur.lane = tv;
                }
                else
                    cur.lane = Wrap(cur.lane + steps, seq::kLanes);
                SayStep(s, t);
                break;
            }
            int d = steps * (held ? 12 : 1);
            if(Roll() && held) // nudge: the note at the cursor up or down
            {
                int to = cur.step, tv = cur.note[t];
                if(!s.Nudge(t, s.PatternOf(t), cur.step, cur.note[t], 0, steps, &to, &tv))
                {
                    snprintf(said, sizeof said, "no note at the cursor");
                    break;
                }
                cur.note[t] = (uint8_t)tv;
                SayStep(s, t);
                break;
            }
            if(Roll())
            {
                cur.note[t] = (uint8_t)Clamp(cur.note[t] + d, 12, 120);
                snprintf(said, sizeof said, "row %s", NoteName(cur.note[t]));
                break;
            }
            seq::Step st = StepAt(s, t);
            if(st.note == 0) // turning the note on an empty step sets it
            {
                cur.note[t] = (uint8_t)Clamp(cur.note[t] + d, 12, 120);
                if(t == seq::kChords)
                    s.SetChord(s.PatternOf(t), cur.step, cur.note[t]);
                else
                {
                    st.note = cur.note[t];
                    PutStep(s, t, st);
                }
            }
            else // the note, or all of a chord's, moves
            {
                st.note = (uint8_t)Clamp(st.note + d, 12, 120);
                for(uint8_t& m : st.more)
                    if(m)
                        m = (uint8_t)Clamp(m + d, 12, 120);
                cur.note[t] = st.note;
                PutStep(s, t, st);
            }
            SayStep(s, t);
            break;
        }
        case 6: // velocity: in the roll the cursor's note's; in the steps all of the step's
        {
            seq::Step st = StepAt(s, t);
            int       d  = 4 * steps;
            if(Roll() && t != seq::kBass && t != seq::kLead) // a drum lane, or one note of a chord
            {
                int value = t == seq::kDrums ? cur.lane : cur.note[t];
                int notes[8], n = seq::StepNotes(t, st, notes), now = -1;
                for(int i = 0; i < n; i++)
                    if(notes[i] == (t == seq::kDrums ? seq::kKitFirstNote + value : value))
                        now = seq::NoteVel(t, st, i);
                if(now < 0)
                {
                    snprintf(said, sizeof said, "no note at the cursor");
                    break;
                }
                s.SetNoteVel(t, s.PatternOf(t), cur.step, value, now + d);
                if(t == seq::kDrums)
                    snprintf(said, sizeof said, "step %d, lane %d: velocity %d", cur.step + 1, value + 1,
                             Clamp(now + d, 1, 127));
                else
                    snprintf(said, sizeof said, "step %d, %s: velocity %d", cur.step + 1, NoteName(value),
                             Clamp(now + d, 1, 127));
                break;
            }
            // the whole step: every note's velocity moves by the same
            st.vel = (uint8_t)Clamp(st.vel + d, 1, 127);
            for(uint8_t& v : st.vels)
                if(v)
                    v = (uint8_t)Clamp(v + d, 1, 127);
            PutStep(s, t, st);
            SayStep(s, t);
            break;
        }
        case 7: // gate: in the roll the cursor's note's; in the steps all of the step's
        {
            seq::Step st = StepAt(s, t);
            char      name[24];
            if(Roll() && t != seq::kBass && t != seq::kLead) // a drum lane, or one note of a chord
            {
                int value = t == seq::kDrums ? cur.lane : cur.note[t], gate = 0;
                if(!s.NoteAt(t, s.PatternOf(t), cur.step, value, nullptr, &gate))
                {
                    snprintf(said, sizeof said, "no note at the cursor");
                    break;
                }
                gate = seq::GateNext(gate, steps);
                s.SetNoteGate(t, s.PatternOf(t), cur.step, value, gate);
                seq::GateName(gate, name, sizeof name);
                if(t == seq::kDrums)
                    snprintf(said, sizeof said, "step %d, lane %d: gate %s", cur.step + 1, value + 1, name);
                else
                    snprintf(said, sizeof said, "step %d, %s: gate %s", cur.step + 1, NoteName(value), name);
                break;
            }
            // the whole step: each note's own gate moves with the step's
            st.gate = (uint16_t)seq::GateNext(st.gate, steps);
            for(uint16_t& g : st.gates)
                if(g)
                    g = (uint16_t)seq::GateNext(g, steps);
            PutStep(s, t, st);
            SayStep(s, t);
            break;
        }
    }
}

void Tap(int e, seq::Sequencer& s)
{
    int t = Track();
    if(e >= 4 && Mixer())
        return TapMixer(e, s);
    switch(e)
    {
        case 0:
        {
            bool playing = s.Playing(); // Play and Stop are taken at the next block
            if(playing)
                s.Stop();
            else
                s.Play();
            snprintf(said, sizeof said, "%s", playing ? "stop" : "play");
        }
            break;
        case 1:
            cur.rec = !cur.rec;
            snprintf(said, sizeof said, "record: %s", cur.rec ? "on" : "off");
            break;
        case 2:
            s.SetMute(t, !s.Muted(t));
            snprintf(said, sizeof said, "%s: %s", seq::TrackName(t), s.Muted(t) ? "muted" : "playing");
            break;
        case 3: break; // E4's tap does nothing; held, it saves
        case 4: // the steps: the step on or off. The roll: the note at the cursor in or out
        {
            if(Roll())
            {
                int r = s.Toggle(t, s.PatternOf(t), cur.step, t == seq::kDrums ? cur.lane : cur.note[t]);
                if(r < 0)
                    snprintf(said, sizeof said, "step %d has %d notes already", cur.step + 1, seq::kChordMax);
                else
                    SayStep(s, t);
                break;
            }
            seq::Step st = StepAt(s, t);
            if(t == seq::kDrums)
                st.note ^= (uint8_t)(1 << cur.lane);
            else if(st.note)
                st.note = 0; // and a chord's other notes with it
            else if(t == seq::kChords)
            {
                s.SetChord(s.PatternOf(t), cur.step, cur.note[t]);
                SayStep(s, t);
                break;
            }
            else
                st.note = cur.note[t];
            PutStep(s, t, st);
            SayStep(s, t);
            break;
        }
        case 5: // audition: the step (in the roll, the cursor's note)
        {
            seq::Step st = StepAt(s, t);
            if(!hooks.key_on)
                break;
            Release();
            if(Roll() || t == seq::kDrums)
                audition[n_audition++] = t == seq::kDrums ? seq::kKitFirstNote + cur.lane : cur.note[t];
            else if(st.note)
                n_audition = seq::StepNotes(t, st, audition);
            else
                audition[n_audition++] = cur.note[t];
            for(int i = 0; i < n_audition; i++)
                hooks.key_on(t, audition[i], st.note ? st.vel : 100);
            audition_track = t;
            audition_off   = daisy::System::GetNow() + 250;
            break;
        }
        case 6:
        {
            seq::Step st = StepAt(s, t);
            st.flags ^= seq::kAccent;
            PutStep(s, t, st);
            SayStep(s, t);
            break;
        }
        case 7:
        {
            seq::Step st = StepAt(s, t);
            st.flags ^= seq::kTie;
            PutStep(s, t, st);
            SayStep(s, t);
            break;
        }
    }
}

void Encoders(rodeo::SatChain& chain, seq::Sequencer& s, uint32_t now)
{
    for(int b = 0; b < kBanks; b++)
    {
        if(enc_bank[b] < 0)
            continue;
        for(int i = 0; i < 4; i++)
        {
            int      e       = 4 * b + i;
            Encoder& n       = enc[e];
            bool     down    = chain.Pressed(enc_bank[b], i);
            int      steps   = chain.EncoderSteps(enc_bank[b], i);
            int      presses = chain.Presses(enc_bank[b], i);
            if(down && !n.was_down)
            {
                n.down_at   = now;
                n.long_done = false;
            }
            if(steps)
            {
                Turn(e, steps, down, s);
                if(down)
                    n.turned = true;
            }
            if((e == 2 || e == 3) && down && !n.turned && !n.long_done && now - n.down_at >= kLongMs)
            {
                n.long_done = true;
                if(e == 2) // E3 held: clear the track's pattern, or undo that
                    ClearOrUndo(s);
                else if(hooks.save) // E4 held: save
                    hooks.save();
            }
            if(!down && (n.was_down || presses > 0) && !n.turned && !n.long_done)
                Tap(e, s);
            if(!down)
                n.turned = false;
            n.was_down = down;
        }
    }
}
} // namespace

void Init(const Hooks& h)
{
    hooks = h;
    for(auto& l : last)
        l = -1.f;
}

const char* Update(rodeo::SatChain& chain, seq::Sequencer& s, bool sounding)
{
    said[0]      = 0;
    uint32_t now = daisy::System::GetNow();
    if(chain.Changed())
        Find(chain);

    // The page's pots pick up from where they are when the page changes
    int place = params::Get(params::kMain), page = params::Get(params::kPage);
    int t     = place ? seq::kTracks + place - 1 : Track();
    if(t != shown_track || page != shown_page)
    {
        // Bank 2 too, when what it sets changes: the tracks' levels everywhere but
        // on the mixer's PAN and SEND
        static int bank2 = 0;
        int        now2  = Mixer() ? page : 0;
        bool       moved = now2 != bank2;
        bank2            = now2;
        shown_track      = t;
        shown_page       = page;
        for(int b = 0; b < (moved ? 2 : 1); b++)
            if(pot_bank[b] >= 0)
                for(int i = 0; i < 4; i++)
                    last[4 * b + i] = chain.Pot(pot_bank[b], i);
    }

    uint8_t pot_level = sounding ? 255 : 20;
    for(int b = 0; b < kBanks; b++)
    {
        if(pot_bank[b] < 0)
            continue;
        for(int i = 0; i < 4; i++)
        {
            int   k = 4 * b + i;
            float x = chain.Pot(pot_bank[b], i);
            if(last[k] >= 0.f && fabsf(x - last[k]) < kMove)
                continue;
            last[k] = x;
            Pot(k, x);
        }
        chain.SetLed(pot_bank[b], pot_level, SAT_LED_STEADY);
    }

    Encoders(chain, s, now);

    if(audition_track >= 0 && (int32_t)(now - audition_off) >= 0)
        Release();

    // LEDs: the beat on bank 1, recording on bank 2
    if(enc_bank[0] >= 0)
    {
        int  step = s.GlobalStep();
        int  meter = params::Get(params::kMeter);
        int  in_bar = step >= 0 ? step % seq::MeterBar(meter) : -1;
        bool beat   = s.Playing() && in_bar >= 0 && in_bar % seq::MeterBeat(meter) == 0;
        chain.SetLed(enc_bank[0], !s.Playing() ? 60 : in_bar == 0 ? 255 : beat ? 140 : 25, SAT_LED_STEADY);
    }
    if(enc_bank[1] >= 0)
        chain.SetLed(enc_bank[1], cur.rec ? 255 : 25, cur.rec && !s.Playing() ? SAT_LED_SLOW_BLINK
                                                                            : SAT_LED_STEADY);
    return said[0] ? said : nullptr;
}

const Cursor& GetCursor()
{
    return cur;
}

void SetRecord(bool on)
{
    cur.rec = on;
}

bool Found()
{
    return pot_bank[0] >= 0 && enc_bank[0] >= 0;
}

int PotBanks()
{
    return (pot_bank[0] >= 0) + (pot_bank[1] >= 0);
}

int EncoderBanks()
{
    return (enc_bank[0] >= 0) + (enc_bank[1] >= 0);
}

const char* NoteName(int note)
{
    static const char* const kNames[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    static char              buf[16];
    snprintf(buf, sizeof buf, "%s%d", kNames[((note % 12) + 12) % 12], note / 12 - 1);
    return buf;
}
} // namespace panel
