// ffmm.cpp - two-screen twin-voice drum synth + sequencer (SDL2 only)
//
// Build:  g++ -O2 -std=c++17 ffmm.cpp $(sdl2-config --cflags --libs) -o ffmm
// Run:    ./ffmm [--fullscreen] [--side|--stack] [--swap] [--window WxH] [--native] [--shot out.bmp]
//
// The app draws ONE surface made of two 1024x768 screens, then scales it (letterboxed) into the window:
//   --side  : 2048x768, left half = top (display) screen, right half = bottom (touch) screen
//   --stack : 1024x1536, top screen above touch screen
//   neither : picks side or stack from the window shape (whichever comes out bigger) and follows resizes; F2 flips it
//   --swap  : exchange which half is the display and which is the touch screen
//   --native: exact 2048x768 window, drawn 1:1 (the BananaOS two-panel case)
//   --window WxH : open a window of that size (testing other screens)
//   --single: ONE screen only: the bottom (touch) GUI, scaled to fill the window (on the display FV_BOTTOM_DISPLAY / --display N)
//   --dual  : two windows, one fullscreen per display: top screen on one display, touch screen on the other
//   --auto  : after SDL starts, use --dual if SDL reports 2+ displays, otherwise --single
//   --display N / --top-display N : which display holds the touch / top screen (default: bottom=1, top=0 when 2+ displays; else 0)
// Touch and mouse positions are mapped back through the same scaling, so they stay right at any window size.
// Desktop: mouse = one finger, SPACE = play/stop, ESC = quit.
//
// Bottom screen (touch):
//   rows 1-2  voice A, 16 steps        tap a step, then play the keyboard to set its note + velocity
//   rows 3-4  voice A mod sequencer    tap/drag a step to set strength; buttons on the right pick the lane
//   rows 5-6  voice B, 16 steps
//   rows 7-8  voice B mod sequencer
//   row 9     16 patterns              while playing, a new pattern starts at the next bar
//   bottom    one-octave keyboard, octave +/-, velocity slider
//   right     A/B tab, wave-mode buttons (MORPH 8BIT ADD SUPER), knobs (MORPH RATIO AMOUNT FEEDBACK TONE DECAY)
//             for the selected voice, BPM, PLAY, RAND, CLEAR
//             PTN A / PTN B tabs (under VOICE A / VOICE B) swap the knobs for the pattern settings of that voice:
//             LEN (1-16 steps) and SPEED (2X 1X 1/2 1/3 1/4) for its note row and for its mod row, so voice A, mod A,
//             voice B and mod B each run their own length and speed (polymeter / polyrhythm); stored per pattern
//   left      SAVE / LOAD open a 12-slot picker: tap a slot (saving over a different slot that already holds
//             something asks for a second tap). The slot you used last is loaded again at start.
//             FM slider (under the knobs): centre = off; toward A, voice A is phase-modulated by voice B;
//             toward B, voice B is phase-modulated by voice A (both voices stay audible)
//             REC: records everything you hear to recordings/recNNN.wav (16-bit stereo); tap again to stop
//
// Synth engine (per voice, Braids 2OP FM/FBFM style):
//   The wave-mode buttons pick the oscillator family (per voice, saved with the slot):
//     MORPH  the original WAVE morph: sine -> saw -> square; the MORPH knob is the morph position.
//     8BIT   the same morph, quantized to 16 levels (lo-fi / crunchy); the MORPH knob is the source shape.
//     ADD    additive synthesis, 1..24 harmonics with 1/k amplitudes, Nyquist-limited; the MORPH knob is brightness.
//     SUPER  five detuned band-limited saws (supersaw-ish, per-voice detuned phases); the MORPH knob is detune width.
//   RATIO sets the modulator/carrier frequency, 0.5x .. 8x with 1:1 at centre.
//         PURE RATIO (button under the mod-lane buttons, per voice) snaps RATIO to simple fractions
//         (1/2 2/3 3/4 4/5 1 5/4 4/3 3/2 5/3 2 5/2 3 4 5 6 7 8); off = continuous. The knob shows the ratio itself.
//   AMOUNT is the FM index (carrier phase depth), FEEDBACK feeds the previous carrier
//   sample back into the modulator phase (Braids FBFM), TONE is the low-pass, DECAY the envelope.
//   (The FM slider above is separate: it is the cross-voice FM between voices A and B.)
//   The modulator always uses the stateless wave (MORPH/8BIT/ADD); SUPER only applies to the carrier,
//   since a detuned-stack modulator mostly makes FM sidebands noisier without a clear benefit.
//
// Controller (SDL game controller; desktop keys in brackets). Every control on the touch screen can be reached.
//   D-pad / left stick  move the focus ring to the nearest control in that direction     [arrows]
//   A                   tap: use the focused control (toggle a step, press a button, pick a pattern...)   [Z]
//                       keys / buttons act at once; steps, knobs and sliders act when A is released
//   hold A + D-pad      change the focused thing: note (up/down semitone, left/right octave), mod strength,
//                       knob / BPM / slider value, wave mode, LEN, SPEED, octave. Holding a direction speeds up.
//   hold A + L / R      big steps (velocity on a note step)
//   B                   clear the step under the focus, otherwise deselect the step the keyboard writes to   [X]
//   X                   show the other voice (the focus keeps its place)        [S]
//   Y                   swap the right panel between knobs and PTN (length / speed)                 [D]
//   L1 / R1             previous / next pattern (queued to the next bar while playing)        [Q / W]
//   START               play / stop         B + START  record      SELECT + START  quit        [ENTER / R]
//   SELECT + D-pad      jump: left = grid, right = knobs / PTN, up = pattern row, down = keyboard    [TAB]
//   SELECT + L1 / R1    previous / next mod lane
//   SELECT + A / B      open the save / load slot picker            [TAB+Z / TAB+X, or F5 / F9]
//                       in the picker: D-pad moves, A picks the slot, B cancels
//   SELECT + X / Y      randomize / clear the focused voice
// Env: FV_GCDB=<gamecontrollerdb.txt>  FV_SWAP_AB=1  FV_SWAP_XY=1  (flip face buttons if they feel mirrored)
//      FV_SAVE=<file>  slot 1's file (default: ffmm.sav next to the executable); slots 2..12 sit beside it as
//                      ffmm.2.sav ... ffmm.12.sav     FV_AUTOSAVE=1  also save to the current slot on exit
//      FV_REC_DIR=<dir>  where recordings go (default: recordings/ next to the executable)
#include <SDL.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdarg>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>
#include <sys/stat.h>
#include <unistd.h>
#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static const int SW = 1024, SH = 768;           // one screen
static const int NSTEP = 16, NPAT = 16, NPAR = 6, NMOD = 5;
// per-pattern playback speed: the step interval is a 16th note divided by SPMUL
static const int NSPD = 5, SPD_1X = 1;
static const char* SPNAME[NSPD] = {"2X", "1X", "1/2", "1/3", "1/4"};
static const double SPMUL[NSPD] = {2.0, 1.0, 0.5, 1.0 / 3.0, 0.25};
// knob 0 was WAVE; it is now MORPH (the amount inside the selected wave mode)
static const char* PNAME[NPAR] = {"MORPH", "RATIO", "AMOUNT", "FEEDBACK", "TONE", "DECAY"};
// mod lane m acts on parameter m+1 (RATIO, AMOUNT, FEEDBACK, TONE, DECAY)

// ---- wave modes: the MORPH knob's meaning depends on the selected family
enum WaveMode { W_MORPH = 0, W_8BIT, W_ADD, W_SUPER, NWAVE };
static const char* WAVENAME[NWAVE] = {"MORPH", "8BIT", "ADD", "SUPER"};
static int waveMode[2] = {0, 0};          // per voice; snapshotted into the Voice at trigger time

// ---- pure ratios: when ratioPure[v] is on, voice v's RATIO snaps to the nearest entry of this table
// (log-frequency distance), so FM sidebands stay harmonic. Off = the continuous 0.5x .. 8x knob as before.
static bool ratioPure[2] = {false, false};
struct PureRatio { int n, d; };
static const PureRatio PURE[] = {{1, 2}, {2, 3}, {3, 4}, {4, 5}, {1, 1}, {5, 4}, {4, 3}, {3, 2}, {5, 3},
                                 {2, 1}, {5, 2}, {3, 1}, {4, 1}, {5, 1}, {6, 1}, {7, 1}, {8, 1}};
static const int NPURE = (int)(sizeof PURE / sizeof PURE[0]);
static inline double ratioOfKnob(float p) { return pow(2.0, (p * 48.0 - 12.0) / 12.0); }       // 0.5x .. 8x, 1:1 at centre
static inline float knobOfRatio(double r) { return (float)((12.0 * log2(r) + 12.0) / 48.0); }
static int pureNearest(float p) {                  // table index closest to knob position p, in log frequency
    int best = 0; float bd = 1e9f;
    for (int i = 0; i < NPURE; i++) {
        float d = fabsf(knobOfRatio((double)PURE[i].n / PURE[i].d) - p);
        if (d < bd) { bd = d; best = i; }
    }
    return best;
}
static inline float pureKnob(int i) { return knobOfRatio((double)PURE[i].n / PURE[i].d); }
// the knob position the voice actually plays, and its text ("3/2", or "1.37x" when not snapped)
static inline float ratioEffective(int v, float p) { return ratioPure[v] ? pureKnob(pureNearest(p)) : p; }
static std::string ratioText(int v, float p) {
    if (ratioPure[v]) {
        const PureRatio& r = PURE[pureNearest(p)];
        return r.d == 1 ? std::to_string(r.n) + "x" : std::to_string(r.n) + "/" + std::to_string(r.d);
    }
    char b[16]; snprintf(b, sizeof b, "%.2fx", ratioOfKnob(p));
    return b;
}

static inline float clampf(float v, float a, float b) { return v < a ? a : (v > b ? b : v); }
static inline int clampi(int v, int a, int b) { return v < a ? a : (v > b ? b : v); }

// ------------------------------------------------------------------ data
struct Step { bool on = false; int note = 48; float vel = 0.8f; };
struct Pattern {
    Step st[2][NSTEP];
    float mod[2][NMOD][NSTEP];
    // four independent sequences: 0 = voice A notes, 1 = voice A mod, 2 = voice B notes, 3 = voice B mod
    int len[4] = {NSTEP, NSTEP, NSTEP, NSTEP};          // loop length 1..16
    int speed[4] = {SPD_1X, SPD_1X, SPD_1X, SPD_1X};    // index into SPNAME / SPMUL
};

static Pattern pat[NPAT];
static float par[2][NPAR] = {{0.0f, 0.5f, 0.6f, 0.15f, 0.7f, 0.35f},
                             {0.9f, 0.5f, 0.0f, 0.0f, 0.95f, 0.10f}};
static float bpm = 120;
static float fmPos = 0;   // FM slider -1..+1: negative = voice A is the carrier (modulated by B), positive = B (modulated by A)
static float fmTone = 0.85f;       // FM TONE knob value (0 = dark, 1 = bright)
static float fmToneLP[2] = {0, 0};   // one filter state per voice's FM source
static bool playing = false;
static int curPat = 0, nextPat = -1;
static int playStep[2] = {-1, -1}, playMod[2] = {-1, -1};   // playheads of the note rows / mod rows

// ------------------------------------------------------------------ audio
struct Voice {
    bool act = false;
    double ph = 0, fmPh = 0, t = 0, f = 440, decT = 0.3, lpa = 0.5, ratio = 1.0;
    float vel = 0, lp = 0, fbPrev = 0, pr[NPAR] = {0}, fmSrc = 0;
    int wmode = 0;                        // wave mode snapshotted at trigger time
    double sp[5] = {0, 0, 0, 0, 0};      // supersaw: one phase accumulator per detuned saw
};
static Voice vo[2];
static SDL_AudioDeviceID dev = 0;
static double sr = 44100;
static double clkL[4] = {0, 0, 0, 0};   // samples until each sequence's next step
static long cntL[4] = {0, 0, 0, 0};     // steps each sequence has played since the pattern (re)started
static float fmOut[2] = {0, 0};          // last output sample of each voice (the FM modulator signal)
static float scopeBuf[1024];
static unsigned scopePos = 0;

struct Lk {
    Lk() { if (dev) SDL_LockAudioDevice(dev); }
    ~Lk() { if (dev) SDL_UnlockAudioDevice(dev); }
};

// ---- recorder: the audio callback pushes 16-bit frames into a ring, a writer thread drains it into a WAV file
static const uint32_t REC_RING = 1u << 19;               // frames (~12 s at 44.1 kHz) of slack for slow SD writes
static int16_t recRing[REC_RING * 2];
static std::atomic<uint32_t> recWr{0}, recRd{0}, recDropped{0};
static std::atomic<bool> recOn{false}, recStopReq{false}, recErr{false};

static void trigger(int v, int note, float vel, const float* mod) {
    Voice& x = vo[v];
    x.vel = vel;
    x.f = 440.0 * pow(2.0, (note - 69) / 12.0);
    for (int i = 0; i < NPAR; i++)
        x.pr[i] = clampf(par[v][i] + (i >= 1 ? 0.6f * mod[i - 1] : 0.f), 0.f, 1.f);
    x.decT = 0.03 * pow(60.0, x.pr[5]);                       // DECAY: 30 ms .. 1.8 s (to -60 dB)
    double cut = std::min(150.0 * pow(110.0, x.pr[4]), sr * 0.45);   // TONE
    x.lpa = 1.0 - exp(-2.0 * M_PI * cut / sr);
    x.pr[1] = ratioEffective(v, x.pr[1]);                      // PURE: snap (after the mod row is added, so mods step through pure ratios)
    x.ratio = ratioOfKnob(x.pr[1]);                           // RATIO: 0.5x .. 8x, 1:1 at centre
    x.ph = 0; x.fmPh = 0; x.fbPrev = 0; x.lp = 0; x.t = 0; x.act = true; // both operators restart together
    x.wmode = waveMode[v];                                    // wave mode is per-note, like the other params
    for (int i = 0; i < 5; i++) x.sp[i] = 0;                  // supersaw stack restarts with the note
}

static inline float polyblep(double t, double dt) {
    if (t < dt) { t /= dt; return (float)(t + t - t * t - 1.0); }
    if (t > 1.0 - dt) { t = (t - 1.0) / dt; return (float)(t * t + t + t + 1.0); }
    return 0.f;
}

// one oscillator with the MORPH shape: 0 = sine, 0.5 = saw, 1 = square
static inline float oscMorph(float shape, double ph, double dt) {
    float phf = (float)ph;
    float sn = sinf(6.2831853f * phf);
    float sw = 2.f * phf - 1.f - polyblep(ph, dt);
    float sq = (phf < 0.5f ? 1.f : -1.f) + polyblep(ph, dt) - polyblep(fmod(ph + 0.5, 1.0), dt);
    return shape < 0.5f ? sn + (sw * 0.7f - sn) * (shape * 2.f)
                        : sw * 0.7f + (sq * 0.55f - sw * 0.7f) * ((shape - 0.5f) * 2.f);
}

// additive: harmonics 1..kmax with 1/k amplitudes; brightness 0..1 -> 1..24 partials, capped at Nyquist
static inline float oscAdd(float bright, double ph, double dt) {
    int kmax = 1 + (int)(bright * 23.f);
    int nyq = dt > 0 ? (int)(0.45 / dt) : kmax;   // don't put partials above Nyquist
    if (kmax > nyq) kmax = nyq;
    if (kmax < 1) kmax = 1;
    float s = 0.f, norm = 0.f;
    for (int k = 1; k <= kmax; k++) {
        float a = 1.f / (float)k;
        double p = (double)k * ph;
        p -= floor(p);
        s += a * sinf(6.2831853f * (float)p);
        norm += a;
    }
    return norm > 0.f ? s / norm * 0.9f : 0.f;
}

// stateless wave dispatch: MORPH = the original morph, 8BIT = morph quantized to 16 levels, ADD = additive.
// SUPER has no stateless form (it needs per-voice phase state), so it falls back to MORPH here —
// it is only used for the modulator; the carrier gets the real supersaw in voiceSample().
static inline float oscWave(int mode, float morph, double ph, double dt) {
    if (mode == W_8BIT) {
        float v = oscMorph(morph, ph, dt);
        float steps = 15.f;                       // 16 levels; the aliasing/crunch is the point
        return roundf(v * steps) / steps;
    }
    if (mode == W_ADD) return oscAdd(morph, ph, dt);
    return oscMorph(morph, ph, dt);
}

// supersaw-ish: 5 band-limited saws detuned around the base phase. `width` 0..1 spreads them
// (-2..+2 steps of width * 0.35%). `offset` is the FM phase deviation, applied at read-out so
// cross FM and self-FM still work on the carrier.
static inline float oscSuper(Voice& x, float width, double dt, double offset) {
    float s = 0.f;
    for (int i = 0; i < 5; i++) {
        double det = (double)(i - 2) * (double)width * 0.0035;
        double dti = dt * (1.0 + det);
        x.sp[i] += dti;
        if (x.sp[i] >= 1.0) x.sp[i] -= 1.0;
        double rp = x.sp[i] + offset;
        rp -= floor(rp);
        float phf = (float)rp;
        s += 2.f * phf - 1.f - polyblep(rp, dti);
    }
    return s * 0.14f;
}

static float voiceSample(Voice& x, double pm = 0.0) {      // pm: phase modulation in cycles (cross FM from the other voice)
    if (!x.act) return 0.f;
    float env = expf(-6.9f * (float)(x.t / x.decT));
    if (env < 0.0004f) { x.act = false; return 0.f; }
    float att = std::min(1.0, x.t / 0.001);
    float wave = x.pr[0], amt = x.pr[2], fbAmt = x.pr[3];
    double f = std::min(x.f, sr * 0.45);
    double dt = f / sr;
    double fMod = std::min(f * x.ratio, sr * 0.45);
    double dtm = fMod / sr;
    x.ph += dt; if (x.ph >= 1.0) x.ph -= 1.0;
    x.fmPh += dtm; if (x.fmPh >= 1.0) x.fmPh -= 1.0;
    // Braids FBFM pulls the FM index back as the modulator frequency climbs, to keep aliasing under
    // control at high pitches / ratios; adapted here from its attenuation curve into a simple ramp.
    float atten = clampf(8000.f / (float)std::max(1000.0, fMod), 0.25f, 1.f);
    float fbDepth = fbAmt * fbAmt * 0.5f * atten;   // cycles of modulator phase per unit of feedback sample
    double fmRead = x.fmPh + fbDepth * x.fbPrev;    // previous carrier sample perturbs the modulator phase
    fmRead -= floor(fmRead);
    float modVal = oscWave(x.wmode, wave, fmRead, dtm);     // modulator: stateless wave in the selected mode (SUPER falls back to MORPH)
    float amtDepth = amt * amt * 4.0f * atten;      // AMOUNT: 0..4 cycles of carrier phase deviation
    double pp = x.ph + pm + amtDepth * modVal;      // only the carrier read-out is modulated; both accumulators keep their own phase
    pp -= floor(pp);
    float o = (x.wmode == W_SUPER) ? oscSuper(x, wave, dt, pm + amtDepth * modVal)   // carrier: detuned stack
                                   : oscWave(x.wmode, wave, pp, dt);                // carrier: stateless wave
    x.fbPrev = o;                                   // Braids: previous_sample = this carrier output, for the next sample
    x.fmSrc = o;                                    // thru-zero fm
    float s = o;
    x.lp += (float)x.lpa * (s - x.lp);
    s = x.lp;
    x.t += 1.0 / sr;
    if (!std::isfinite(s)) { x.lp = 0; x.fbPrev = 0; return 0.f; } //sanitize if sound breaks
    return s * env * att * x.vel * 0.7f;
}

static Pattern& P() { return pat[curPat]; }

// one step of sequence l. Mod rows run first within a sample, so a note that lands on the same instant as a
// mod step sees that step's value; otherwise it sees the mod step that most recently played.
static void fireLane(int l) {
    Pattern& p = P();
    int v = l >> 1, idx = (int)(cntL[l] % p.len[l]);
    if (l & 1) playMod[v] = idx;
    else {
        playStep[v] = idx;
        Step& st = p.st[v][idx];
        if (st.on) {
            int mi = playMod[v] < 0 ? 0 : playMod[v];
            float m[NMOD];
            for (int k = 0; k < NMOD; k++) m[k] = p.mod[v][k][mi];
            trigger(v, st.note, st.vel, m);
        }
    }
    cntL[l]++;
}
// the sequence with the longest cycle (steps / speed); a queued pattern starts when it comes round
static int masterLane() {
    Pattern& p = P();
    int m = 0;
    for (int l = 1; l < 4; l++) if (p.len[l] / SPMUL[p.speed[l]] > p.len[m] / SPMUL[p.speed[m]] + 1e-9) m = l;
    return m;
}
static const int LANE_ORDER[4] = {1, 3, 0, 2};

static void audioCb(void*, Uint8* stream, int len) {
    float* o = (float*)stream;
    int n = len / (int)(sizeof(float) * 2);
    float toneCut = std::min(150.f * powf(110.f, fmTone), (float)sr * 0.45f);  // same curve as TONE
    float toneCoeff = 1.f - expf(-6.2831853f * toneCut / sr);
    for (int i = 0; i < n; i++) {
        if (playing) {
            if (nextPat >= 0) {
                int m = masterLane();
                if (clkL[m] <= 0 && cntL[m] % P().len[m] == 0) {          // queued pattern: everything restarts together
                    curPat = nextPat; nextPat = -1;
                    for (int l = 0; l < 4; l++) { clkL[l] = 0; cntL[l] = 0; }
                }
            }
            for (int k = 0; k < 4; k++) {
                int l = LANE_ORDER[k];
                if (clkL[l] <= 0) { fireLane(l); clkL[l] += sr * 15.0 / bpm / SPMUL[P().speed[l]]; }   // 16ths / that sequence's speed
                clkL[l] -= 1.0;
            }
        }
        // cross FM: the carrier's phase is pushed around by the other voice's previous output sample
        float fp = fmPos, fd = 9.0f * fabsf(fp);          // linear now, up to 9 cycles at full
        float srcA = vo[0].fmSrc, srcB = vo[1].fmSrc;
        fmToneLP[0] += toneCoeff * (srcA - fmToneLP[0]);
        fmToneLP[1] += toneCoeff * (srcB - fmToneLP[1]);
        if (!std::isfinite(fmToneLP[0])) fmToneLP[0] = 0;
        if (!std::isfinite(fmToneLP[1])) fmToneLP[1] = 0;
        float a = voiceSample(vo[0], fp < 0 ? fd * fmToneLP[1] : 0.0);
        float b = voiceSample(vo[1], fp > 0 ? fd * fmToneLP[0] : 0.0);
        fmOut[0] = a; fmOut[1] = b;
        float s = tanhf((a + b) * 0.9f);
        if (recOn.load(std::memory_order_relaxed)) {          // feed the recorder (never blocks; drops frames if the disk lags)
            uint32_t w = recWr.load(std::memory_order_relaxed);
            if (w - recRd.load(std::memory_order_acquire) < REC_RING) {
                int16_t q = (int16_t)(clampf(s, -1.f, 1.f) * 32767.f);
                recRing[(w & (REC_RING - 1)) * 2] = recRing[(w & (REC_RING - 1)) * 2 + 1] = q;
                recWr.store(w + 1, std::memory_order_release);
            } else recDropped.fetch_add(1, std::memory_order_relaxed);
        }
        scopeBuf[scopePos++ & 1023] = s;
        o[2 * i] = o[2 * i + 1] = s;
    }
}

// ------------------------------------------------------------------ drawing
static SDL_Renderer* ren;
static SDL_Rect topR{0, 0, SW, SH}, botR{SW, 0, SW, SH};
static int winW = 2 * SW, winH = SH;           // size of the app's own surface (two 1024x768 screens), NOT the window
static bool stackLayout = false, swapScreens = false;
static bool oneSurf = false;                   // surface is ONE 1024x768 screen (single mode, or each window of dual mode)
static void applyLayout() {
    if (oneSurf) { topR = {0, 0, SW, SH}; botR = {0, 0, SW, SH}; winW = SW; winH = SH; return; }
    if (stackLayout) { topR = {0, 0, SW, SH}; botR = {0, SH, SW, SH}; winW = SW; winH = 2 * SH; }
    else             { topR = {0, 0, SW, SH}; botR = {SW, 0, SW, SH}; winW = 2 * SW; winH = SH; }
    if (swapScreens) std::swap(topR, botR);
}
// The surface is drawn into an offscreen texture and scaled (letterboxed) into whatever the window is.
// Pointer positions are mapped back through the same rectangle, so touch/mouse stay correct at any size.
static SDL_Texture* surf = nullptr;
static SDL_Rect dstR{0, 0, 0, 0};              // where the surface lands in the window's output pixels
static int outW = 0, outH = 0;                 // renderer output size (pixels)
static int winPtW = 1, winPtH = 1;             // window size in pointer units (differs from output on HiDPI)
static bool directDraw = false;                // window is exactly the surface size: skip the offscreen copy
static void updateTarget() {
    SDL_GetRendererOutputSize(ren, &outW, &outH);
    SDL_GetWindowSize(SDL_RenderGetWindow(ren), &winPtW, &winPtH);
    outW = std::max(outW, 1); outH = std::max(outH, 1); winPtW = std::max(winPtW, 1); winPtH = std::max(winPtH, 1);
    float sc = std::min((float)outW / winW, (float)outH / winH);
    if (sc >= 1.f && sc < 1.0001f && outW == winW && outH == winH) directDraw = true; else directDraw = false;
    int w = std::max(1, (int)(winW * sc)), h = std::max(1, (int)(winH * sc));
    dstR = {(outW - w) / 2, (outH - h) / 2, w, h};
    if (directDraw) { dstR = {0, 0, winW, winH}; }
    int tw = 0, th = 0;
    if (surf) SDL_QueryTexture(surf, nullptr, nullptr, &tw, &th);
    if (!directDraw && (!surf || tw != winW || th != winH)) {
        if (surf) SDL_DestroyTexture(surf);
        surf = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, winW, winH);
        if (!surf) fprintf(stderr, "offscreen texture: %s\n", SDL_GetError());
    }
}
// ---- dual-window mode (--dual): one fullscreen window per display, each with its own renderer + 1024x768 offscreen texture
struct View { SDL_Window* win = nullptr; SDL_Renderer* rn = nullptr; SDL_Texture* tex = nullptr; SDL_Rect dst{0, 0, SW, SH};
              int oW = 1, oH = 1, pW = 1, pH = 1; bool top = false; };
static std::vector<View> views;
static void updateView(View& v) {
    SDL_GetRendererOutputSize(v.rn, &v.oW, &v.oH); SDL_GetWindowSize(v.win, &v.pW, &v.pH);
    v.oW = std::max(v.oW, 1); v.oH = std::max(v.oH, 1); v.pW = std::max(v.pW, 1); v.pH = std::max(v.pH, 1);
    float sc = std::min((float)v.oW / SW, (float)v.oH / SH);
    int w = std::max(1, (int)(SW * sc)), h = std::max(1, (int)(SH * sc));
    v.dst = {(v.oW - w) / 2, (v.oH - h) / 2, w, h};
    if (!v.tex) { v.tex = SDL_CreateTexture(v.rn, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, SW, SH);
                  if (!v.tex) fprintf(stderr, "offscreen texture: %s\n", SDL_GetError()); }
}
static void mapView(const View& v, float px, float py, float& sx, float& sy) {
    float ox = px * (float)v.oW / v.pW, oy = py * (float)v.oH / v.pH;
    sx = (ox - v.dst.x) * SW / (float)v.dst.w;
    sy = (oy - v.dst.y) * SH / (float)v.dst.h;
}
// window pointer position (in pointer units; fx/fy are the same position as 0..1 for finger events) -> surface pixels
static void mapPtr(float px, float py, float& sx, float& sy) {
    float ox = px * (float)outW / winPtW, oy = py * (float)outH / winPtH;
    sx = (ox - dstR.x) * winW / (float)dstR.w;
    sy = (oy - dstR.y) * winH / (float)dstR.h;
}
// pick side-by-side or stacked for a window of w x h: whichever gets the bigger scale
static bool wantStack(int w, int h) {
    return std::min((float)w / SW, (float)h / (2 * SH)) > std::min((float)w / (2 * SW), (float)h / SH) * 1.0001f;
}

static void setc(Uint32 c) { SDL_SetRenderDrawColor(ren, (c >> 16) & 255, (c >> 8) & 255, c & 255, 255); }
static void R(int x, int y, int w, int h, Uint32 c) { setc(c); SDL_Rect r{x, y, w, h}; SDL_RenderFillRect(ren, &r); }
static void O(int x, int y, int w, int h, Uint32 c) { setc(c); SDL_Rect r{x, y, w, h}; SDL_RenderDrawRect(ren, &r); }
static Uint32 dim(Uint32 c, float k) {
    return (clampi((int)(((c >> 16) & 255) * k), 0, 255) << 16) | (clampi((int)(((c >> 8) & 255) * k), 0, 255) << 8) |
           clampi((int)((c & 255) * k), 0, 255);
}

// 5x7 font, columns, bit0 = top row
static const uint8_t F_DIG[10][5] = {
    {0x3E, 0x51, 0x49, 0x45, 0x3E}, {0x00, 0x42, 0x7F, 0x40, 0x00}, {0x42, 0x61, 0x51, 0x49, 0x46},
    {0x21, 0x41, 0x45, 0x4B, 0x31}, {0x18, 0x14, 0x12, 0x7F, 0x10}, {0x27, 0x45, 0x45, 0x45, 0x39},
    {0x3C, 0x4A, 0x49, 0x49, 0x30}, {0x01, 0x71, 0x09, 0x05, 0x03}, {0x36, 0x49, 0x49, 0x49, 0x36},
    {0x06, 0x49, 0x49, 0x29, 0x1E}};
static const uint8_t F_ALP[26][5] = {
    {0x7E, 0x11, 0x11, 0x11, 0x7E}, {0x7F, 0x49, 0x49, 0x49, 0x36}, {0x3E, 0x41, 0x41, 0x41, 0x22},
    {0x7F, 0x41, 0x41, 0x22, 0x1C}, {0x7F, 0x49, 0x49, 0x49, 0x41}, {0x7F, 0x09, 0x09, 0x09, 0x01},
    {0x3E, 0x41, 0x49, 0x49, 0x7A}, {0x7F, 0x08, 0x08, 0x08, 0x7F}, {0x00, 0x41, 0x7F, 0x41, 0x00},
    {0x20, 0x40, 0x41, 0x3F, 0x01}, {0x7F, 0x08, 0x14, 0x22, 0x41}, {0x7F, 0x40, 0x40, 0x40, 0x40},
    {0x7F, 0x02, 0x0C, 0x02, 0x7F}, {0x7F, 0x04, 0x08, 0x10, 0x7F}, {0x3E, 0x41, 0x41, 0x41, 0x3E},
    {0x7F, 0x09, 0x09, 0x09, 0x06}, {0x3E, 0x41, 0x51, 0x21, 0x5E}, {0x7F, 0x09, 0x19, 0x29, 0x46},
    {0x46, 0x49, 0x49, 0x49, 0x31}, {0x01, 0x01, 0x7F, 0x01, 0x01}, {0x3F, 0x40, 0x40, 0x40, 0x3F},
    {0x1F, 0x20, 0x40, 0x20, 0x1F}, {0x3F, 0x40, 0x38, 0x40, 0x3F}, {0x63, 0x14, 0x08, 0x14, 0x63},
    {0x07, 0x08, 0x70, 0x08, 0x07}, {0x61, 0x51, 0x49, 0x45, 0x43}};

static const uint8_t* glyph(char c) {
    static const uint8_t sp[5] = {0, 0, 0, 0, 0}, plus[5] = {8, 8, 0x3E, 8, 8}, minus[5] = {8, 8, 8, 8, 8},
                         hash[5] = {0x14, 0x7F, 0x14, 0x7F, 0x14}, dot[5] = {0, 0x60, 0x60, 0, 0},
                         slash[5] = {0x20, 0x10, 0x08, 0x04, 0x02}, colon[5] = {0, 0x36, 0x36, 0, 0}, gt[5] = {0x41, 0x22, 0x14, 0x08, 0};
    if (c >= '0' && c <= '9') return F_DIG[c - '0'];
    if (c >= 'A' && c <= 'Z') return F_ALP[c - 'A'];
    if (c >= 'a' && c <= 'z') return F_ALP[c - 'a'];
    switch (c) { case '+': return plus; case '-': return minus; case '#': return hash; case '.': return dot; case '/': return slash; case ':': return colon; case '>': return gt; }
    return sp;
}
static int TW(const std::string& t, int s) { return (int)t.size() * 6 * s; }
static void T(int x, int y, int s, const std::string& t, Uint32 c) {
    setc(c);
    for (char ch : t) {
        const uint8_t* g = glyph(ch);
        for (int col = 0; col < 5; col++)
            for (int row = 0; row < 7; row++)
                if ((g[col] >> row) & 1) { SDL_Rect r{x + col * s, y + row * s, s, s}; SDL_RenderFillRect(ren, &r); }
        x += 6 * s;
    }
}
static void TC(int cx, int y, int s, const std::string& t, Uint32 c) { T(cx - TW(t, s) / 2, y, s, t, c); }

static void arc(int cx, int cy, int r, float a0, float a1, int th, Uint32 c) {
    setc(c);
    for (float a = a0; a <= a1; a += 0.03f) {
        SDL_Rect q{(int)(cx + cosf(a) * r) - th / 2, (int)(cy + sinf(a) * r) - th / 2, th, th};
        SDL_RenderFillRect(ren, &q);
    }
}
static void knob(int cx, int cy, int r, float v, const std::string& lab, Uint32 c, const std::string& val = "") {
    const float A0 = 2.356f, SWP = 4.712f;  // 135 deg, 270 deg sweep
    arc(cx, cy, r, A0, A0 + SWP, 6, 0x2a2f3a);
    arc(cx, cy, r, A0, A0 + SWP * v, 6, c);
    float a = A0 + SWP * v;
    setc(0xffffff);
    int p0 = val.empty() ? r - 22 : r - 6;                  // with a readout in the centre the pointer is just a tick on the ring
    SDL_RenderDrawLine(ren, (int)(cx + cosf(a) * p0), (int)(cy + sinf(a) * p0),
                       (int)(cx + cosf(a) * (r - 3)), (int)(cy + sinf(a) * (r - 3)));
    if (!val.empty()) TC(cx, cy - 7, 2, val, 0xffffff);    // e.g. "3/2" or "1.37x" (replaces a 0-100 number)
    TC(cx, cy + r + 8, 2, lab, 0xaab0c0);
}
static std::string noteName(int n) {
    static const char* nm[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    return std::string(nm[n % 12]) + std::to_string(n / 12 - 1);
}

static const Uint32 CA = 0x4fc3f7, CB = 0xffa24f;

// ------------------------------------------------------------------ touch-screen layout
static SDL_Rect cellR(int row, int col) { return {24 + col * 70, 24 + row * 62 + (row / 2) * 10, 64, 56}; }
static SDL_Rect patR(int i) { return {24 + i * 35, 560, 31, 40}; }
static SDL_Rect tgtR(int v, int j) { return {594, (v ? 292 : 24) + 3 + j * 50, 80, 46}; }
static SDL_Rect tabR(int v) { return {700 + v * 160, 20, 150, 38}; }        // VOICE A / VOICE B: knobs page
static SDL_Rect ptnR(int v) { return {700 + v * 160, 62, 150, 30}; }        // PTN A / PTN B: length + speed page
// wave-mode buttons: a row between the PTN tabs and the knobs (knobs page only)
static SDL_Rect waveR(int m) { return {700 + m * 78, 98, 74, 30}; }
// PTN page: section s = 0 note row, 1 mod row; each has a LEN - / n / + row and a SPEED row
static int secY(int s) { return 108 + s * 116; }
static SDL_Rect lenMR(int s) { return {700, secY(s) + 20, 40, 40}; }
static SDL_Rect lenBR(int s) { return {740, secY(s) + 20, 70, 40}; }
static SDL_Rect lenPR(int s) { return {810, secY(s) + 20, 40, 40}; }
static SDL_Rect spdR(int s, int i) { return {700 + i * 62, secY(s) + 66, 58, 40}; }
static void knobPos(int i, int& cx, int& cy) {
    if (i < 6) { cx = 755 + (i % 3) * 105; cy = 182 + (i / 3) * 100; }   // shifted down to make room for the wave buttons
    else { cx = 755; cy = 526; }  // BPM
}
static const SDL_Rect playR{835, 486, 175, 56}, randR{835, 552, 85, 48}, clrR{925, 552, 85, 48};
static const SDL_Rect fmToneR{700, 430, 310, 36}, fmR{700, 364, 310, 40};
static const SDL_Rect octMR{700, 610, 60, 40}, octPR{950, 610, 60, 40}, velR{700, 684, 310, 56};
static const int FM_THUMB = 16;
static float fmFromX(int x) {                                                // thumb centre -> -1..+1, sticky in the middle
    float v = clampf(((x - fmR.x - FM_THUMB / 2) / (float)(fmR.w - FM_THUMB)) * 2.f - 1.f, -1.f, 1.f);
    return fabsf(v) < 0.06f ? 0.f : v;
}
static const SDL_Rect pureR{594, 550, 90, 44};                               // PURE RATIO switch for the shown voice
static const SDL_Rect saveR{594, 600, 90, 44}, loadR{594, 652, 90, 44}, recR{594, 704, 90, 48};
static SDL_Rect keyW(int i) { return {24 + i * 80, 618, 78, 100}; }
static SDL_Rect keyB(int i) { return {(i + 1) * 80, 618, 48, 62}; }  // black key after white key i
static const int WS[7] = {0, 2, 4, 5, 7, 9, 11}, BI[5] = {0, 1, 3, 4, 5};
static bool inside(const SDL_Rect& r, int x, int y) { return x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h; }

// ------------------------------------------------------------------ UI state + actions
static int selV = 0;                  // voice shown on the knobs / PTN page
static bool ptnPage = false;          // right panel shows PTN (length + speed) instead of the knobs
static int modSel[2] = {0, 0};        // lane shown on each mod sequencer
static int edV = -1, edI = -1;        // step the keyboard writes to
static int curOct = 3, curNote = 48;
static float curVel = 0.8f;
static bool padActive = false, quitReq = false;   // padActive: show the controller cursor
static std::string msg;                           // short status line on the top screen
static Uint32 msgUntil = 0;
static void flash(const char* m) { msg = m; msgUntil = SDL_GetTicks() + 2000; }
static void togglePure(int v) {
    {   Lk l;
        ratioPure[v] = !ratioPure[v];
        if (ratioPure[v]) par[v][1] = pureKnob(pureNearest(par[v][1]));   // jump the knob onto the nearest pure ratio
    }
    flash(ratioPure[v] ? "PURE RATIO ON" : "PURE RATIO OFF");
}
static SDL_AudioSpec wantSpec{}, haveSpec{};
static Uint32 nextAudioTry = 0;
static bool ensureAudio() {
    if (dev) { SDL_PauseAudioDevice(dev, 0); return true; }
    wantSpec.freq = 44100;
    wantSpec.format = AUDIO_F32SYS;
    wantSpec.channels = 2;
    wantSpec.samples = 512;
    wantSpec.callback = audioCb;
    dev = SDL_OpenAudioDevice(nullptr, 0, &wantSpec, &haveSpec, 0);
    if (!dev) {
        fprintf(stderr, "audio: %s (will retry)\n", SDL_GetError());
        return false;
    }
    sr = haveSpec.freq;
    SDL_PauseAudioDevice(dev, 0);   // new devices start paused; this starts the callback
    printf("audio: %s %dHz\n", SDL_GetCurrentAudioDriver(), (int)haveSpec.freq);
    return true;
}
static void togglePlay() {
    if (!playing && !ensureAudio()) {
        flash("NO AUDIO DEVICE - TAP PLAY TO RETRY");
        return;
    }
    Lk l;
    playing = !playing;
    if (playing) { for (int k = 0; k < 4; k++) { clkL[k] = 0; cntL[k] = 0; } playMod[0] = playMod[1] = -1; }
    else playStep[0] = playStep[1] = playMod[0] = playMod[1] = -1;
}
static void preview(int v, int note, float vel) {
    if (!ensureAudio()) { flash("NO AUDIO DEVICE"); return; }
    Lk l;
    float z[NMOD] = {0};
    trigger(v, note, vel, z);
}
static void randomize(int v) {
    Lk l;
    static const int sc[5] = {0, 3, 5, 7, 10};
    int base = v ? 60 : 36;
    for (int i = 0; i < NSTEP; i++) {
        Step& s = P().st[v][i];
        s.on = (rand() % 100) < (i % 4 == 0 ? 60 : 30);
        s.note = base + sc[rand() % 5] + (rand() % 3 == 0 ? 12 : 0);
        s.vel = 0.4f + 0.6f * (rand() / (float)RAND_MAX);
        for (int m = 0; m < NMOD; m++)
            P().mod[v][m][i] = (rand() % 100 < 18) ? 0.2f + 0.8f * (rand() / (float)RAND_MAX) : 0.f;
    }
    edI = -1;
}
static void clearVoice(int v) {
    Lk l;
    for (int i = 0; i < NSTEP; i++) {
        P().st[v][i].on = false;
        for (int m = 0; m < NMOD; m++) P().mod[v][m][i] = 0.f;
    }
    edI = -1;
}
static void changeLen(int lane, int d) { Lk l; P().len[lane] = clampi(P().len[lane] + d, 1, NSTEP); }
static void setSpeed(int lane, int i) { Lk l; P().speed[lane] = clampi(i, 0, NSPD - 1); }

// ---- save / load: one binary file with every pattern (notes, mods, length, speed), the knobs and the BPM
static std::string savePath = "ffmm.sav";
// new magic is FVS6 (adds the per-voice wave mode after the knobs); V5 / V5-old / V4 / V3 / V2 / V1 are legacy formats
static const char SAVE_MAGIC[4] = {'F', 'V', 'S', '7'}, SAVE_MAGIC_V6[4] = {'F', 'V', 'S', '6'}, SAVE_MAGIC_V5[4] = {'F', 'V', 'S', '5'}, SAVE_MAGIC_V5OLD[4] = {'T', 'V', 'S', '5'}, SAVE_MAGIC_V4[4] = {'T', 'V', 'S', '4'}, SAVE_MAGIC_V3[4] = {'T', 'V', 'S', '3'}, SAVE_MAGIC_V2[4] = {'T', 'V', 'S', '2'}, SAVE_MAGIC_V1[4] = {'T', 'V', 'S', '1'};

static bool saveFile(const std::string& path) {
    std::string tmp = path + ".tmp";
    FILE* f = fopen(tmp.c_str(), "wb");
    if (!f) return false;
    bool ok = true;
    auto W = [&](const void* p, size_t n) { if (ok && fwrite(p, 1, n, f) != n) ok = false; };
    W(SAVE_MAGIC, 4);
    float b = bpm; W(&b, 4);
    W(par, sizeof par);
    W(waveMode, sizeof waveMode);               // V6: per-voice wave mode, right after the knobs
    { uint8_t rp[2] = {ratioPure[0], ratioPure[1]}; W(rp, 2); }   // V7: per-voice pure-ratio switch
    int32_t cp = curPat; W(&cp, 4);
    float fmv = fmPos; W(&fmv, 4);
    for (int i = 0; i < NPAT; i++) {
        const Pattern& p = pat[i];
        int32_t ln[4], sp[4];
        for (int l = 0; l < 4; l++) { ln[l] = p.len[l]; sp[l] = p.speed[l]; }
        W(ln, 16); W(sp, 16);
        for (int v = 0; v < 2; v++)
            for (int k = 0; k < NSTEP; k++) {
                uint8_t on = p.st[v][k].on; int32_t note = p.st[v][k].note; float vel = p.st[v][k].vel;
                W(&on, 1); W(&note, 4); W(&vel, 4);
            }
        W(p.mod, sizeof p.mod);
    }
    if (fflush(f) != 0) ok = false;
    if (ok) fsync(fileno(f));
    if (fclose(f) != 0) ok = false;
    if (ok && rename(tmp.c_str(), path.c_str()) != 0) {
        remove(path.c_str());
        ok = rename(tmp.c_str(), path.c_str()) == 0;
    }
    if (!ok) remove(tmp.c_str());
    return ok;
}

static float fin(float v, float def) { return std::isfinite(v) ? v : def; }

static bool loadFile(const std::string& path) {
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return false;
    bool ok = true;
    auto Rd = [&](void* p, size_t n) { if (ok && fread(p, 1, n, f) != n) ok = false; };
    char mg[4] = {0};
    Rd(mg, 4);
    int ver = memcmp(mg, SAVE_MAGIC, 4) == 0 ? 7 : memcmp(mg, SAVE_MAGIC_V6, 4) == 0 ? 6 : (memcmp(mg, SAVE_MAGIC_V5, 4) == 0 || memcmp(mg, SAVE_MAGIC_V5OLD, 4) == 0) ? 5 : memcmp(mg, SAVE_MAGIC_V4, 4) == 0 ? 4 : memcmp(mg, SAVE_MAGIC_V3, 4) == 0 ? 3 : memcmp(mg, SAVE_MAGIC_V2, 4) == 0 ? 2 : (memcmp(mg, SAVE_MAGIC_V1, 4) == 0 ? 1 : 0);
    if (!ok || !ver) { fclose(f); return false; }
    float b = 120, pr[2][NPAR];
    int32_t cp = 0, wm[2] = {0, 0};
    uint8_t rp[2] = {0, 0};
    std::vector<Pattern> tmp(NPAT);
    float fmv = 0;
    Rd(&b, 4); Rd(pr, sizeof pr);
    if (ver >= 6) Rd(wm, sizeof wm);            // wave modes only exist from V6 on; older saves default to MORPH
    if (ver >= 7) Rd(rp, 2);                    // pure-ratio switches only exist from V7 on; older saves default to off
    Rd(&cp, 4);
    if (ver >= 3) Rd(&fmv, 4);
    for (Pattern& p : tmp) {
        int32_t ln[4] = {NSTEP, NSTEP, NSTEP, NSTEP}, sp[4] = {SPD_1X, SPD_1X, SPD_1X, SPD_1X};
        if (ver >= 2) { Rd(ln, 16); Rd(sp, 16); }
        else {                              // v1: one length per voice (notes and mod alike), one speed per pattern
            int32_t l2[2] = {NSTEP, NSTEP}, s1 = SPD_1X;
            Rd(l2, 8); Rd(&s1, 4);
            for (int l = 0; l < 4; l++) { ln[l] = l2[l >> 1]; sp[l] = s1; }
        }
        for (int l = 0; l < 4; l++) { p.len[l] = clampi(ln[l], 1, NSTEP); p.speed[l] = clampi(sp[l], 0, NSPD - 1); }
        for (int v = 0; v < 2; v++) {
            for (int k = 0; k < NSTEP; k++) {
                uint8_t on = 0; int32_t note = 48; float vel = 0.8f;
                Rd(&on, 1); Rd(&note, 4); Rd(&vel, 4);
                p.st[v][k].on = on != 0;
                p.st[v][k].note = clampi(note, 0, 127);
                p.st[v][k].vel = clampf(fin(vel, 0.8f), 0.05f, 1.f);
            }
        }
        Rd(p.mod, sizeof p.mod);
        for (int v = 0; v < 2; v++)
            for (int m = 0; m < NMOD; m++)
                for (int k = 0; k < NSTEP; k++) p.mod[v][m][k] = clampf(fin(p.mod[v][m][k], 0.f), 0.f, 1.f);
        if (ver == 4) {                     // WAVE1 FM WAVE2 TONE NOISE DECAY -> WAVE RATIO AMOUNT FEEDBACK TONE DECAY
            for (int v = 0; v < 2; v++) {
                float old[NMOD][NSTEP];
                memcpy(old, p.mod[v], sizeof old);
                for (int k = 0; k < NSTEP; k++) {
                    p.mod[v][0][k] = 0.f;               // RATIO: no old equivalent
                    p.mod[v][1][k] = old[0][k];         // AMOUNT <- FM
                    p.mod[v][2][k] = 0.f;               // FEEDBACK: no old equivalent
                    p.mod[v][3][k] = old[2][k];         // TONE
                    p.mod[v][4][k] = old[4][k];         // DECAY
                }
            }
        } else if (ver <= 3) {              // WAVE TONE ZAP NOISE DECAY DIST -> WAVE RATIO AMOUNT FEEDBACK TONE DECAY
            for (int v = 0; v < 2; v++) {
                float old[NMOD][NSTEP];
                memcpy(old, p.mod[v], sizeof old);
                for (int k = 0; k < NSTEP; k++) {
                    p.mod[v][0][k] = 0.f;               // RATIO: no old equivalent
                    p.mod[v][1][k] = 0.f;               // AMOUNT: no old equivalent
                    p.mod[v][2][k] = 0.f;               // FEEDBACK: no old equivalent
                    p.mod[v][3][k] = old[0][k];         // TONE
                    p.mod[v][4][k] = old[3][k];         // DECAY
                }
            }
        }
    }
    fclose(f);
    if (!ok) return false;
    Lk l;                                   // the audio thread reads all of this
    for (int i = 0; i < NPAT; i++) pat[i] = tmp[i];
    for (int v = 0; v < 2; v++) waveMode[v] = clampi(wm[v], 0, NWAVE - 1);
    for (int v = 0; v < 2; v++) ratioPure[v] = rp[v] != 0;
    for (int v = 0; v < 2; v++) {
        float old[NPAR], np[NPAR];
        for (int i = 0; i < NPAR; i++) old[i] = clampf(fin(pr[v][i], 0.5f), 0.f, 1.f);
        if (ver >= 5) { for (int i = 0; i < NPAR; i++) np[i] = old[i]; }
        else if (ver == 4) {                // WAVE1 FM WAVE2 TONE NOISE DECAY
            np[0] = old[0]; np[1] = 0.5f; np[2] = old[1]; np[3] = 0.f; np[4] = old[3]; np[5] = old[5];
        } else {                            // WAVE TONE ZAP NOISE DECAY DIST
            np[0] = old[0]; np[1] = 0.5f; np[2] = 0.f; np[3] = 0.f; np[4] = old[1]; np[5] = old[4];
        }
        for (int i = 0; i < NPAR; i++) { par[v][i] = np[i]; vo[v].pr[i] = np[i]; }
    }
    bpm = clampf(fin(b, 120.f), 60.f, 200.f);
    fmPos = clampf(fin(fmv, 0.f), -1.f, 1.f);
    curPat = clampi(cp, 0, NPAT - 1); nextPat = -1;
    edV = edI = -1;
    return true;
}
// ---- slots: slot 1 is the plain save file (so saves from older builds are slot 1), slots 2.. sit beside it
static const int NSLOT = 12, PICK_COLS = 4;
static int curSlot = -1;                                // slot last saved to / loaded from (-1 = none yet)
static float slotBpm[NSLOT];                            // < 0 = empty; else the BPM stored there (shown in the picker)
static std::string slotPath(int k) {
    if (k == 0) return savePath;
    size_t slash = savePath.find_last_of('/'), dot = savePath.find_last_of('.');
    if (dot == std::string::npos || (slash != std::string::npos && dot < slash)) return savePath + "." + std::to_string(k + 1);
    return savePath.substr(0, dot) + "." + std::to_string(k + 1) + savePath.substr(dot);
}
static std::string metaPath() { return savePath + ".slot"; }          // remembers which slot to load at start
static void writeMeta() { FILE* f = fopen(metaPath().c_str(), "w"); if (f) { fprintf(f, "%d\n", curSlot); fclose(f); } }
static int readMeta() {
    FILE* f = fopen(metaPath().c_str(), "r");
    int k = -1;
    if (f) { if (fscanf(f, "%d", &k) != 1) k = -1; fclose(f); }
    return (k >= 0 && k < NSLOT) ? k : -1;
}
static void refreshSlots() {
    for (int k = 0; k < NSLOT; k++) {
        slotBpm[k] = -1.f;
        FILE* f = fopen(slotPath(k).c_str(), "rb");
        if (!f) continue;
        char mg[4]; float b;                                              // every format starts: magic, bpm
        if (fread(mg, 1, 4, f) == 4 && (!memcmp(mg, SAVE_MAGIC, 4) || !memcmp(mg, SAVE_MAGIC_V5, 4) || !memcmp(mg, SAVE_MAGIC_V5OLD, 4) || !memcmp(mg, SAVE_MAGIC_V4, 4) || !memcmp(mg, SAVE_MAGIC_V3, 4) || !memcmp(mg, SAVE_MAGIC_V2, 4) || !memcmp(mg, SAVE_MAGIC_V1, 4))
            && fread(&b, 4, 1, f) == 1 && std::isfinite(b)) slotBpm[k] = b;
        fclose(f);
    }
}
static int pickMode = 0, pickSel = 0, pickArm = -1;     // pickMode: 0 closed, 1 save, 2 load
static Uint32 pickArmUntil = 0;
static void openPicker(int mode) { refreshSlots(); pickMode = mode; pickSel = curSlot >= 0 ? curSlot : 0; pickArm = -1; }
static void pickClose() { pickMode = 0; pickArm = -1; }
static void doSave() { openPicker(1); }
static void doLoad() { openPicker(2); }
static void pickChoose(int k) {
    char b[32];
    if (pickMode == 1) {
        bool occupied = slotBpm[k] >= 0;
        if (occupied && k != curSlot && !(pickArm == k && SDL_GetTicks() < pickArmUntil)) {   // don't silently overwrite another slot
            pickArm = k; pickArmUntil = SDL_GetTicks() + 2500;
            return;
        }
        if (saveFile(slotPath(k))) { curSlot = k; writeMeta(); snprintf(b, sizeof b, "SAVED SLOT %d", k + 1); }
        else snprintf(b, sizeof b, "SAVE FAILED");
        flash(b); pickClose();
    } else if (pickMode == 2) {
        if (slotBpm[k] < 0) { snprintf(b, sizeof b, "SLOT %d EMPTY", k + 1); flash(b); return; }
        if (loadFile(slotPath(k))) { curSlot = k; writeMeta(); snprintf(b, sizeof b, "LOADED SLOT %d", k + 1); }
        else snprintf(b, sizeof b, "LOAD FAILED");
        flash(b); pickClose();
    }
}
static SDL_Rect pickPanelR() { return {104, 169, 816, 430}; }
static SDL_Rect pickCell(int k) { SDL_Rect p = pickPanelR(); return {p.x + 16 + (k % PICK_COLS) * 200, p.y + 64 + (k / PICK_COLS) * 100, 184, 84}; }
static SDL_Rect pickCancelR() { SDL_Rect p = pickPanelR(); return {p.x + 16, p.y + 364, p.w - 32, 50}; }

// ---- recording
static bool recording = false;
static SDL_Thread* recTh = nullptr;
static std::string recDir = "recordings/", recPath, recName;

static void put16(unsigned char* b, uint32_t v) { b[0] = v & 255; b[1] = (v >> 8) & 255; }
static void put32(unsigned char* b, uint32_t v) { put16(b, v & 0xffff); put16(b + 2, v >> 16); }
static void wavHeader(unsigned char* h, uint32_t rate, uint32_t dataBytes) {
    memcpy(h, "RIFF", 4); put32(h + 4, 36 + dataBytes); memcpy(h + 8, "WAVEfmt ", 8);
    put32(h + 16, 16); put16(h + 20, 1); put16(h + 22, 2);               // PCM, stereo
    put32(h + 24, rate); put32(h + 28, rate * 4); put16(h + 32, 4); put16(h + 34, 16);
    memcpy(h + 36, "data", 4); put32(h + 40, dataBytes);
}
static int recThread(void*) {
    FILE* f = fopen(recPath.c_str(), "wb");
    unsigned char h[44];
    uint32_t rate = (uint32_t)sr, bytes = 0;
    wavHeader(h, rate, 0);
    if (!f || fwrite(h, 1, 44, f) != 44) { recErr = true; if (f) fclose(f); f = nullptr; }
    static int16_t chunk[4096 * 2];
    for (;;) {
        bool stop = recStopReq.load(std::memory_order_acquire);   // read before the write index: a stop sees every frame
        uint32_t w = recWr.load(std::memory_order_acquire), r = recRd.load(std::memory_order_relaxed);
        while (r != w) {
            uint32_t n = std::min<uint32_t>(w - r, 4096);
            for (uint32_t i = 0; i < n; i++) {
                uint32_t k = ((r + i) & (REC_RING - 1)) * 2;
                chunk[2 * i] = recRing[k]; chunk[2 * i + 1] = recRing[k + 1];
            }
            if (f && fwrite(chunk, 4, n, f) != n) recErr = true;   // keep draining so the ring never fills
            if (!recErr) bytes += n * 4;
            r += n;
            recRd.store(r, std::memory_order_release);
        }
        if (stop) break;
        SDL_Delay(15);
    }
    if (f) {
        wavHeader(h, rate, bytes);
        if (fseek(f, 0, SEEK_SET) != 0 || fwrite(h, 1, 44, f) != 44) recErr = true;
        fflush(f); fsync(fileno(f));
        if (fclose(f) != 0) recErr = true;
    }
    return 0;
}
static void startRec() {
    if (recording) return;
    if (!dev) { flash("NO AUDIO"); return; }
    mkdir(recDir.c_str(), 0755);
    char name[32];
    int n = 1;
    for (; n < 10000; n++) {                      // first free recNNN.wav (the handheld may have no clock to name files by)
        snprintf(name, sizeof name, "rec%03d.wav", n);
        FILE* t = fopen((recDir + name).c_str(), "rb");
        if (!t) break;
        fclose(t);
    }
    recPath = recDir + name; recName = std::string("REC") + std::string(name).substr(3, 3);
    recWr = 0; recRd = 0; recDropped = 0; recStopReq = false; recErr = false;
    recTh = SDL_CreateThread(recThread, "rec", nullptr);
    if (!recTh) { flash("REC FAILED"); return; }
    { Lk l; recOn = true; }
    recording = true;
    printf("recording to %s\n", recPath.c_str());
    flash(recName.c_str());
}
static void stopRec(bool failed = false) {
    if (!recording) return;
    { Lk l; recOn = false; }                      // after this no callback is still feeding the ring
    recStopReq = true;
    SDL_WaitThread(recTh, nullptr);
    recTh = nullptr; recording = false;
    uint32_t secs = (uint32_t)(recWr.load() / sr);
    printf("recording finished: %s, %us, %u frames dropped%s\n", recPath.c_str(), secs, recDropped.load(), failed ? " (write error)" : "");
    char b[48];
    if (failed || recErr) flash("REC FAILED");
    else { snprintf(b, sizeof b, "SAVED %s %02u:%02u%s", recName.c_str(), secs / 60, secs % 60, recDropped ? " GAPS" : ""); flash(b); }
}
static void toggleRec() { if (recording) stopRec(); else startRec(); }

static void tapNoteStep(int v, int i) {
    {
        Lk l;
        Step& s = P().st[v][i];
        if (!s.on) { s.on = true; s.note = curNote; s.vel = curVel; edV = v; edI = i; }
        else if (edV == v && edI == i) { s.on = false; edV = edI = -1; }
        else { edV = v; edI = i; }
        if (s.on) { curNote = s.note; curVel = s.vel; }
    }
    selV = v;
}
static void pressKey(int semi) {
    int n = 12 * (curOct + 1) + semi, v = selV;
    curNote = n;
    if (edI >= 0) {
        v = edV;
        Lk l;
        Step& s = P().st[edV][edI];
        s.note = n; s.vel = curVel; s.on = true;
    }
    preview(v, n, curVel);
}

enum GK { G_KNOB, G_STEP, G_VEL, G_FM, G_FMTONE};
struct Grab { GK k = G_KNOB; int a = 0, b = 0, c = 0, d = 0; float y0 = 0, v0 = 0; bool moved = false, wasOn = false; };
static std::map<long long, Grab> grabs;

static void ptrDown(long long id, float px, float py) {
    padActive = false;
    if (px < botR.x || py < botR.y || px >= botR.x + SW || py >= botR.y + SH) return;
    int x = (int)px - botR.x, y = (int)py - botR.y;
    if (pickMode) {
        for (int k = 0; k < NSLOT; k++) if (inside(pickCell(k), x, y)) { pickSel = k; pickChoose(k); return; }
        if (inside(pickCancelR(), x, y) || !inside(pickPanelR(), x, y)) pickClose();
        return;
    }
    Grab g;
    for (int row = 0; row < 8; row++)
        for (int col = 0; col < 8; col++) {
            if (!inside(cellR(row, col), x, y)) continue;
            int p = row / 2, v = p / 2, idx = (row & 1) * 8 + col;
            if (!(p & 1)) { tapNoteStep(v, idx); return; }
            Lk l;
            float& m = P().mod[v][modSel[v]][idx];
            g.k = G_STEP; g.a = v; g.b = idx; g.c = modSel[v]; g.d = curPat; g.y0 = (float)y;
            g.wasOn = m > 0; if (!g.wasOn) m = 0.5f;
            g.v0 = m; selV = v;
            grabs[id] = g;
            return;
        }
    for (int i = 0; i < NPAT; i++)
        if (inside(patR(i), x, y)) {
            if (!playing) { curPat = i; nextPat = -1; edI = -1; }
            else { Lk l; nextPat = (i == curPat) ? -1 : i; }
            return;
        }
    for (int v = 0; v < 2; v++)
        for (int j = 0; j < NMOD; j++)
            if (inside(tgtR(v, j), x, y)) { modSel[v] = j; selV = v; return; }
    for (int v = 0; v < 2; v++) {
        if (inside(tabR(v), x, y)) { selV = v; ptnPage = false; return; }
        if (inside(ptnR(v), x, y)) { selV = v; ptnPage = true; return; }
    }
    if (!ptnPage)                                            // wave-mode buttons, above the knobs
        for (int m = 0; m < NWAVE; m++)
            if (inside(waveR(m), x, y)) { waveMode[selV] = m; flash(WAVENAME[m]); return; }
    for (int i = 0; i < 7; i++) {
        if (ptnPage && i < 6) continue;                // the knobs are not shown on the PTN page
        int cx, cy; knobPos(i, cx, cy);
        if ((x - cx) * (x - cx) + (y - cy) * (y - cy) < 46 * 46) {
            g.k = G_KNOB; g.a = i; g.b = selV; g.y0 = (float)y;
            g.v0 = i < 6 ? par[selV][i] : (bpm - 60.f) / 140.f;
            grabs[id] = g;
            return;
        }
    }
    if (ptnPage)
        for (int sec = 0; sec < 2; sec++) {
            int lane = selV * 2 + sec;
            if (inside(lenMR(sec), x, y)) { changeLen(lane, -1); return; }
            if (inside(lenPR(sec), x, y)) { changeLen(lane, +1); return; }
            for (int i = 0; i < NSPD; i++) if (inside(spdR(sec, i), x, y)) { setSpeed(lane, i); return; }
        }
    if (inside(pureR, x, y)) { togglePure(selV); return; }
    if (inside(saveR, x, y)) { doSave(); return; }
    if (inside(loadR, x, y)) { doLoad(); return; }
    if (inside(recR, x, y)) { toggleRec(); return; }
    if (inside(playR, x, y)) { togglePlay(); return; }
    if (inside(randR, x, y)) { randomize(selV); return; }
    if (inside(clrR, x, y)) { clearVoice(selV); return; }
    if (inside(octMR, x, y)) { curOct = clampi(curOct - 1, 1, 6); return; }
    if (inside(octPR, x, y)) { curOct = clampi(curOct + 1, 1, 6); return; }
    if (x >= fmR.x && x < fmR.x + fmR.w && y >= fmR.y - 8 && y < fmR.y + fmR.h + 6) {     // a little slack above/below the track
        g.k = G_FM; grabs[id] = g;
        Lk l; fmPos = fmFromX(x);
        return;
    }
    if (inside(fmToneR, x, y)) {
        g.k = G_FMTONE; grabs[id] = g;
        Lk l; fmTone = clampf((x - fmToneR.x) / (float)fmToneR.w, 0.f, 1.f);
        return;
    }
    if (inside(velR, x, y)) {
        g.k = G_VEL; grabs[id] = g;
        curVel = clampf((x - velR.x) / (float)velR.w, 0.05f, 1.f);
        if (edI >= 0) { Lk l; P().st[edV][edI].vel = curVel; }
        return;
    }
    for (int i = 0; i < 5; i++) if (inside(keyB(BI[i]), x, y)) { pressKey(WS[BI[i]] + 1); return; }
    for (int i = 0; i < 7; i++) if (inside(keyW(i), x, y)) { pressKey(WS[i]); return; }
}

static void ptrMove(long long id, float px, float py) {
    padActive = false;
    auto it = grabs.find(id);
    if (it == grabs.end()) return;
    Grab& g = it->second;
    int x = (int)px - botR.x, y = (int)py - botR.y;
    if (g.k == G_KNOB) {
        float v = clampf(g.v0 + (g.y0 - y) / 200.f, 0.f, 1.f);
        Lk l;
        if (g.a == 1 && ratioPure[g.b]) v = pureKnob(pureNearest(v));      // detents: the knob only rests on pure ratios
        if (g.a < 6) par[g.b][g.a] = v; else bpm = 60.f + 140.f * v;
        if (g.a == 1) { std::string t = "RATIO " + ratioText(g.b, v); flash(t.c_str()); }
    } else if (g.k == G_STEP) {
        float dy = g.y0 - y;
        if (fabsf(dy) > 6) g.moved = true;
        if (g.moved) { Lk l; pat[g.d].mod[g.a][g.c][g.b] = clampf(g.v0 + dy / 110.f, 0.02f, 1.f); }
    } else if (g.k == G_VEL) {
        curVel = clampf((x - velR.x) / (float)velR.w, 0.05f, 1.f);
        if (edI >= 0) { Lk l; P().st[edV][edI].vel = curVel; }
    } else if (g.k == G_FMTONE) {
        Lk l; fmTone = clampf((x - fmToneR.x) / (float)fmToneR.w, 0.f, 1.f);
    } else if (g.k == G_FM) {
        Lk l; fmPos = fmFromX(x);
    }
}

static void ptrUp(long long id) {
    auto it = grabs.find(id);
    if (it == grabs.end()) return;
    Grab& g = it->second;
    if (g.k == G_STEP && !g.moved && g.wasOn) { Lk l; pat[g.d].mod[g.a][g.c][g.b] = 0.f; }  // tap on a lit mod step clears it
    grabs.erase(it);
}

// ------------------------------------------------------------------ controller
enum { B_UP, B_DOWN, B_LEFT, B_RIGHT, B_A, B_B, B_X, B_Y, B_L1, B_R1, B_SEL, B_START, NB };
static std::vector<SDL_GameController*> pads;
static bool swapAB = false, swapXY = false;
static bool prevB[NB];
static Uint32 repAt[4];

// ---- controller focus ---------------------------------------------------------------------------
// Every control on the touch screen is a "widget". The D-pad moves a focus ring to the nearest widget in
// that direction (like a menu), so the pad can reach everything touch can. Which one is focused is kept as
// an identity (kind + two indices) so it survives the knob page / PTN page swap.
enum WK { W_CELL, W_PAT, W_LANE, W_TAB, W_PTNTAB, W_KNOB, W_BPM, W_LENM, W_LENP, W_SPD, W_WAVE, W_FM, W_FMTONE,
          W_SAVE, W_LOAD, W_REC, W_PLAY, W_RAND, W_CLR, W_OCTM, W_OCTP, W_VEL, W_KEY, W_PURE };
struct Wid { WK k; int a, b; SDL_Rect nav, draw; };
static std::vector<Wid> wids;
static WK fK = W_CELL; static int fA = 0, fB = 0;      // focused widget (cell: a = row, b = col; key: a = semitone)
static int lastCellRow = 0, lastCellCol = 0, lastPanelK = W_KNOB, lastPanelA = 0, lastPanelB = 0;
static float lastCx = 0, lastCy = 0;
static bool aHeld = false, aChord = false, bHeld = false, bChord = false;   // A / B: tap on release unless used as a modifier
static int repN[4];                                     // how many auto-repeats of each D-pad direction so far

static void buildWids() {
    wids.clear();
    auto add = [&](WK k, int a, int b, SDL_Rect nav, SDL_Rect draw) { wids.push_back({k, a, b, nav, draw}); };
    auto add1 = [&](WK k, int a, int b, SDL_Rect r) { add(k, a, b, r, r); };
    for (int row = 0; row < 8; row++) for (int col = 0; col < 8; col++) add1(W_CELL, row, col, cellR(row, col));
    for (int i = 0; i < NPAT; i++) add1(W_PAT, i, 0, patR(i));
    for (int v = 0; v < 2; v++) for (int j = 0; j < NMOD; j++) add1(W_LANE, v, j, tgtR(v, j));
    for (int v = 0; v < 2; v++) { add1(W_TAB, v, 0, tabR(v)); add1(W_PTNTAB, v, 0, ptnR(v)); }
    if (!ptnPage) {
        for (int i = 0; i < 6; i++) { int cx, cy; knobPos(i, cx, cy); add1(W_KNOB, i, 0, SDL_Rect{cx - 44, cy - 44, 88, 104}); }
        for (int m = 0; m < NWAVE; m++) add1(W_WAVE, m, 0, waveR(m));
    } else {
        for (int sec = 0; sec < 2; sec++) {
            add1(W_LENM, sec, 0, lenMR(sec)); add1(W_LENP, sec, 0, lenPR(sec));
            for (int i = 0; i < NSPD; i++) add1(W_SPD, sec, i, spdR(sec, i));
        }
    }
    { int cx, cy; knobPos(6, cx, cy); add1(W_BPM, 0, 0, SDL_Rect{cx - 44, cy - 44, 88, 104}); }
    add(W_FM, 0, 0, SDL_Rect{fmR.x, fmR.y - 20, fmR.w, fmR.h + 20}, SDL_Rect{fmR.x - 4, fmR.y - 22, fmR.w + 8, fmR.h + 26});
    add(W_FMTONE, 0, 0, SDL_Rect{fmToneR.x, fmToneR.y - 20, fmToneR.w, fmToneR.h + 20}, SDL_Rect{fmToneR.x - 4, fmToneR.y - 22, fmToneR.w + 8, fmToneR.h + 26});
    add1(W_PURE, 0, 0, pureR);
    add1(W_SAVE, 0, 0, saveR); add1(W_LOAD, 0, 0, loadR); add1(W_REC, 0, 0, recR);
    add1(W_PLAY, 0, 0, playR); add1(W_RAND, 0, 0, randR); add1(W_CLR, 0, 0, clrR);
    add1(W_OCTM, 0, 0, octMR); add1(W_OCTP, 0, 0, octPR);
    add(W_VEL, 0, 0, SDL_Rect{velR.x, velR.y - 18, velR.w, velR.h + 18}, SDL_Rect{velR.x - 4, velR.y - 22, velR.w + 8, velR.h + 26});
    // keys in pitch order, one row for navigation (the black keys sit between the white ones on screen)
    for (int i = 0; i < 7; i++) {
        SDL_Rect k = keyW(i);
        add(W_KEY, WS[i], 0, SDL_Rect{k.x + k.w / 2 - 18, 640, 36, 60}, k);
    }
    for (int i = 0; i < 5; i++) {
        SDL_Rect k = keyB(BI[i]);
        add(W_KEY, WS[BI[i]] + 1, 0, SDL_Rect{k.x + k.w / 2 - 18, 640, 36, 60}, k);
    }
}
static int focusIdx() {
    for (size_t i = 0; i < wids.size(); i++) if (wids[i].k == fK && wids[i].a == fA && wids[i].b == fB) return (int)i;
    int best = 0; float bd = 1e9f;                       // the focused widget is gone (page swap): take the nearest one
    for (size_t i = 0; i < wids.size(); i++) {
        float dx = wids[i].nav.x + wids[i].nav.w / 2.f - lastCx, dy = wids[i].nav.y + wids[i].nav.h / 2.f - lastCy;
        if (wids[i].k == W_CELL || wids[i].k == W_PAT) continue;
        float d = dx * dx + dy * dy;
        if (d < bd) { bd = d; best = (int)i; }
    }
    return best;
}
static bool bkValid = false;
static void setFocus(const Wid& w) {
    bkValid = false;
    fK = w.k; fA = w.a; fB = w.b;
    lastCx = w.nav.x + w.nav.w / 2.f; lastCy = w.nav.y + w.nav.h / 2.f;
    if (w.k == W_CELL) { lastCellRow = w.a; lastCellCol = w.b; selV = w.a / 4; }
    else if (w.k != W_PAT && w.k != W_KEY) { lastPanelK = w.k; lastPanelA = w.a; lastPanelB = w.b; }
}
static const Wid& curWid() { buildWids(); int i = focusIdx(); bool k = bkValid; setFocus(wids[i]); bkValid = k; return wids[i]; }
static void cellInfo(const Wid& w, int& v, int& idx, bool& mod) { int p = w.a / 2; v = p / 2; mod = p & 1; idx = (w.a & 1) * 8 + w.b; }
static int focusVoice() { const Wid& w = curWid(); return w.k == W_CELL ? w.a / 4 : (w.k == W_LANE || w.k == W_TAB || w.k == W_PTNTAB) ? w.a : selV; }

static WK bkK = W_CELL, bkToK = W_CELL; static int bkA = 0, bkB = 0, bkToA = 0, bkToB = 0, bkDx = 0, bkDy = 0;   // where the last move came from
// is candidate c on the pressed side of f? (edges, with a few pixels of tolerance); also gives the gaps used for scoring
static bool onSide(const Wid& f, const Wid& c, int dx, int dy, float& along, float& gap, float& perp) {
    const SDL_Rect &F = f.nav, &C = c.nav;
    float fx = F.x + F.w / 2.f, fy = F.y + F.h / 2.f, cx = C.x + C.w / 2.f, cy = C.y + C.h / 2.f;
    if (dx > 0) { if (C.x < F.x + F.w - 6) return false; along = std::max(0, C.x - (F.x + F.w)); }
    else if (dx < 0) { if (C.x + C.w > F.x + 6) return false; along = std::max(0, F.x - (C.x + C.w)); }
    else if (dy > 0) { if (C.y < F.y + F.h - 6) return false; along = std::max(0, C.y - (F.y + F.h)); }
    else { if (C.y + C.h > F.y + 6) return false; along = std::max(0, F.y - (C.y + C.h)); }
    if (dx) { gap = std::max(0.f, (float)std::max(C.y - (F.y + F.h), F.y - (C.y + C.h))); perp = fabsf(cy - fy); }
    else    { gap = std::max(0.f, (float)std::max(C.x - (F.x + F.w), F.x - (C.x + C.w))); perp = fabsf(cx - fx); }
    return gap <= 50.f;                                      // nothing close enough on that side: stay put
}
static void moveFocus(int dx, int dy) {
    const Wid f = curWid();
    int best = -1; float bs = 1e9f;
    for (size_t i = 0; i < wids.size(); i++) {
        const Wid& c = wids[i];
        if (c.k == f.k && c.a == f.a && c.b == f.b) continue;
        float along, gap, perp;
        if (!onSide(f, c, dx, dy, along, gap, perp)) continue;
        if (bkValid && dx == -bkDx && dy == -bkDy && f.k == bkToK && f.a == bkToA && f.b == bkToB && c.k == bkK && c.a == bkA && c.b == bkB) { best = (int)i; bs = -1; break; }   // "back" undoes the last move
        float score = along + 2.f * gap + 0.4f * perp;
        if (score < bs) { bs = score; best = (int)i; }
    }
    if (best >= 0) {
        Wid t = wids[best];
        setFocus(t);
        bkValid = true; bkK = f.k; bkA = f.a; bkB = f.b; bkToK = t.k; bkToA = t.a; bkToB = t.b; bkDx = dx; bkDy = dy;
    }
}
static void jumpZone(int dx, int dy) {                      // SELECT + D-pad: hop between the screen's regions
    buildWids();
    WK k; int a = 0, b = 0;
    if (dx < 0) { k = W_CELL; a = lastCellRow; b = lastCellCol; }
    else if (dx > 0) { k = (WK)lastPanelK; a = lastPanelA; b = lastPanelB; }
    else if (dy < 0) { k = W_PAT; a = curPat; }
    else { k = W_KEY; a = ((curNote % 12) + 12) % 12; }
    for (const Wid& w : wids) if (w.k == k && w.a == a && w.b == b) { setFocus(w); return; }
    for (const Wid& w : wids) if (w.k == k) { setFocus(w); return; }
    if (dx > 0) { WK k2 = ptnPage ? W_LENM : W_KNOB; for (const Wid& w : wids) if (w.k == k2) { setFocus(w); return; } }   // that widget is on the other page
}

static bool adjustable(WK k) {
    return k == W_CELL || k == W_KNOB || k == W_BPM || k == W_FM || k == W_FMTONE || k == W_VEL || k == W_LENM || k == W_LENP || k == W_SPD || k == W_WAVE || k == W_OCTM || k == W_OCTP;
}
static void flashf(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
static void flashf(const char* fmt, ...) {
    char b[64]; va_list ap; va_start(ap, fmt); vsnprintf(b, sizeof b, fmt, ap); va_end(ap); flash(b);
}
static float accel(int rep) { return rep < 5 ? 1.f : (rep < 14 ? 3.f : 8.f); }   // holding a direction speeds up

// hold A + D-pad (coarse = false) or hold A + L/R (coarse = true): change whatever has the focus
static void editFocus(int dx, int dy, int rep, bool coarse) {
    const Wid f = curWid();
    int dir = coarse ? dx : dx - dy;                         // up / right = more
    float m = accel(rep);
    switch (f.k) {
    case W_CELL: {
        int v, idx; bool mod; cellInfo(f, v, idx, mod);
        selV = v;
        if (!mod) {
            int note, vel100;
            {   Lk l;
                Step& s = P().st[v][idx];
                if (!s.on) { s.on = true; s.note = curNote; s.vel = curVel; }       // editing an empty step writes it
                if (coarse) s.vel = clampf(s.vel + 0.05f * dir, 0.05f, 1.f);
                else s.note = clampi(s.note + (-dy + 12 * dx), 12, 108);
                curNote = s.note; curVel = s.vel; edV = v; edI = idx;
                note = s.note; vel100 = (int)(s.vel * 100.f + 0.5f);
            }
            preview(v, note, P().st[v][idx].vel);
            flashf("%s VEL %d", noteName(note).c_str(), vel100);
        } else {
            Lk l;
            float& mm = P().mod[v][modSel[v]][idx];
            if (mm <= 0) mm = 0.5f;
            mm = clampf(mm + (coarse ? 0.2f : 0.05f * m) * dir, 0.02f, 1.f);
            flashf("%s %d", PNAME[modSel[v] + 1], (int)(mm * 100.f + 0.5f));
        }
        break;
    }
    case W_KNOB: {
        Lk l; float& p = par[selV][f.a];
        if (f.a == 1 && ratioPure[selV]) {                   // pure ratios: one table entry per press (3 with L / R)
            p = pureKnob(clampi(pureNearest(p) + dir * (coarse ? 3 : 1), 0, NPURE - 1));
            flashf("RATIO %s", ratioText(selV, p).c_str());
            break;
        }
        p = clampf(p + (coarse ? 0.1f : 0.02f * m) * dir, 0.f, 1.f);
        if (f.a == 1) flashf("RATIO %s", ratioText(selV, p).c_str());
        else flashf("%s %d", PNAME[f.a], (int)(p * 100.f + 0.5f));
        break;
    }
    case W_WAVE: waveMode[selV] = clampi(waveMode[selV] + dir, 0, NWAVE - 1); flash(WAVENAME[waveMode[selV]]); break;
    case W_BPM: { Lk l; bpm = clampf(bpm + (coarse ? 10.f : m) * dir, 60.f, 200.f); flashf("BPM %d", (int)(bpm + 0.5f)); break; }
    case W_FM: {
        Lk l; fmPos = clampf(roundf((fmPos + (coarse ? 0.25f : 0.05f * (m > 1.f ? 2.f : 1.f)) * dir) * 20.f) / 20.f, -1.f, 1.f);
        if (fabsf(fmPos) < 0.03f) { fmPos = 0; flash("FM OFF"); } else flashf("FM %s %d", fmPos < 0 ? "B>A" : "A>B", (int)(fabsf(fmPos) * 100.f + 0.5f));
        break;
    }
    case W_FMTONE: { Lk l; fmTone = clampf(fmTone + (coarse ? 0.25f : 0.05f * m) * dir, 0.f, 1.f); flashf("FM TONE %d", (int)(fmTone * 100.f + 0.5f)); break; }
    case W_VEL: {
        curVel = clampf(curVel + (coarse ? 0.25f : 0.05f * m) * dir, 0.05f, 1.f);
        if (edI >= 0) { Lk l; P().st[edV][edI].vel = curVel; }
        flashf("VELOCITY %d", (int)(curVel * 100.f + 0.5f));
        break;
    }
    case W_LENM: case W_LENP: { int lane = selV * 2 + f.a; changeLen(lane, dir * (coarse ? 4 : 1)); flashf("LEN %d", P().len[lane]); break; }
    case W_SPD: { int lane = selV * 2 + f.a; setSpeed(lane, P().speed[lane] + dir); flashf("SPEED %s", SPNAME[P().speed[lane]]); break; }
    case W_OCTM: case W_OCTP: curOct = clampi(curOct + dir, 1, 6); flashf("OCTAVE %d", curOct); break;
    default: break;
    }
}

// a plain tap of A on the focused widget: what touching it would do
static void activate(const Wid& f) {
    switch (f.k) {
    case W_CELL: {
        int v, idx; bool mod; cellInfo(f, v, idx, mod);
        if (!mod) { tapNoteStep(v, idx); Step s = P().st[v][idx]; if (s.on) preview(v, s.note, s.vel); }
        else { Lk l; float& m = P().mod[v][modSel[v]][idx]; m = m > 0 ? 0.f : 0.5f; selV = v; }
        break;
    }
    case W_PAT:
        if (!playing) { curPat = f.a; nextPat = -1; edI = -1; }
        else { Lk l; nextPat = (f.a == curPat) ? -1 : f.a; }
        break;
    case W_LANE: modSel[f.a] = f.b; selV = f.a; break;
    case W_TAB: selV = f.a; ptnPage = false; break;
    case W_PTNTAB: selV = f.a; ptnPage = true; break;
    case W_KNOB:
        if (f.a == 1) flashf("RATIO %s", ratioText(selV, par[selV][1]).c_str());
        else flashf("%s %d", PNAME[f.a], (int)(par[selV][f.a] * 100.f + 0.5f));
        break;
    case W_PURE: togglePure(selV); break;
    case W_WAVE: waveMode[selV] = f.a; flash(WAVENAME[f.a]); break;
    case W_BPM: flashf("BPM %d", (int)(bpm + 0.5f)); break;
    case W_FM: { Lk l; fmPos = 0; } flash("FM OFF"); break;
    case W_FMTONE: flashf("FM TONE %d", (int)(fmTone * 100.f + 0.5f)); break;
    case W_VEL: flashf("VELOCITY %d", (int)(curVel * 100.f + 0.5f)); break;
    case W_LENM: changeLen(selV * 2 + f.a, -1); break;
    case W_LENP: changeLen(selV * 2 + f.a, +1); break;
    case W_SPD: setSpeed(selV * 2 + f.a, f.b); break;
    case W_SAVE: doSave(); break;
    case W_LOAD: doLoad(); break;
    case W_REC: toggleRec(); break;
    case W_PLAY: togglePlay(); break;
    case W_RAND: randomize(selV); break;
    case W_CLR: clearVoice(selV); break;
    case W_OCTM: curOct = clampi(curOct - 1, 1, 6); break;
    case W_OCTP: curOct = clampi(curOct + 1, 1, 6); break;
    case W_KEY: pressKey(f.a); break;
    }
}
static void clearFocus() {                                  // B: clear the step under the focus, else just deselect
    const Wid f = curWid();
    if (f.k == W_CELL) {
        int v, idx; bool mod; cellInfo(f, v, idx, mod);
        Lk l;
        if (!mod) { Step& s = P().st[v][idx]; if (s.on) { s.on = false; if (edV == v && edI == idx) edV = edI = -1; return; } }
        else { float& m = P().mod[v][modSel[v]][idx]; if (m > 0) { m = 0; return; } }
    }
    edV = edI = -1;
}
static void swapVoice() {                                   // X: look at the other voice, keeping the place
    const Wid f = curWid();
    selV ^= 1;
    buildWids();
    WK k = f.k; int a = f.a, b = f.b;
    if (k == W_CELL) a = (a + 4) % 8;
    else if (k == W_LANE || k == W_TAB || k == W_PTNTAB) a ^= 1;
    for (const Wid& w : wids) if (w.k == k && w.a == a && w.b == b) { setFocus(w); break; }
    selV = (k == W_CELL) ? a / 4 : selV;
    flash(selV ? "VOICE B" : "VOICE A");
}

static void padStep(const bool* c, Uint32 now) {
    bool changed = false;
    for (int i = 0; i < NB; i++) if (c[i] != prevB[i]) changed = true;
    if (changed) padActive = true;
    auto press = [&](int b) { return c[b] && !prevB[b]; };
    auto release = [&](int b) { return !c[b] && prevB[b]; };
    if (pickMode) {                              // the slot picker owns the pad while it is open
        if (press(B_UP)) pickSel = (pickSel + NSLOT - PICK_COLS) % NSLOT;
        if (press(B_DOWN)) pickSel = (pickSel + PICK_COLS) % NSLOT;
        if (press(B_LEFT)) pickSel = (pickSel + NSLOT - 1) % NSLOT;
        if (press(B_RIGHT)) pickSel = (pickSel + 1) % NSLOT;
        if (press(B_A)) pickChoose(pickSel);
        else if (press(B_B)) pickClose();
        aHeld = bHeld = false;
        memcpy(prevB, c, sizeof(prevB));
        return;
    }
    bool sel = c[B_SEL];
    bool anyOther = false;                       // some other button went down this frame
    for (int i = 0; i < NB; i++) if (i != B_A && i != B_B && press(i)) anyOther = true;
    if (aHeld && anyOther) aChord = true;
    if (bHeld && anyOther) bChord = true;

    if (press(B_START)) { if (sel) quitReq = true; else if (c[B_B]) toggleRec(); else togglePlay(); }
    if (press(B_A)) {
        if (sel) { doSave(); aChord = true; }                   // SELECT + A
        else {
            const Wid f = curWid();
            if (adjustable(f.k)) { aHeld = true; aChord = false; }   // wait: a tap fires on release, A + pad edits
            else activate(f);                                    // buttons, keys, patterns: act at once
        }
    }
    if (release(B_A) && aHeld) { aHeld = false; if (!aChord) activate(curWid()); }
    if (!c[B_A]) aHeld = false;
    if (press(B_B)) { if (sel) { doLoad(); bChord = true; } else { bHeld = true; bChord = false; } }
    if (release(B_B) && bHeld) { bHeld = false; if (!bChord) clearFocus(); }
    if (!c[B_B]) bHeld = false;

    if (press(B_X)) { if (sel) randomize(focusVoice()); else swapVoice(); }
    if (press(B_Y)) { if (sel) clearVoice(focusVoice()); else { curWid(); ptnPage = !ptnPage; flash(ptnPage ? "PTN PAGE" : "KNOB PAGE"); } }

    int sh = (press(B_R1) ? 1 : 0) - (press(B_L1) ? 1 : 0);
    if (sh) {
        if (sel) { int v = focusVoice(); modSel[v] = (modSel[v] + sh + NMOD) % NMOD; selV = v; flashf("MOD LANE %s", PNAME[modSel[v] + 1]); }
        else if (aHeld) { aChord = true; editFocus(sh, 0, 0, true); }          // A + L / R: big steps (level on a note step)
        else {
            int t = clampi((nextPat >= 0 ? nextPat : curPat) + sh, 0, NPAT - 1);
            if (!playing) { curPat = t; nextPat = -1; edI = -1; }
            else { Lk l; nextPat = (t == curPat) ? -1 : t; }
        }
    }
    static const int dirB[4] = {B_UP, B_DOWN, B_LEFT, B_RIGHT}, ddx[4] = {0, 0, -1, 1}, ddy[4] = {-1, 1, 0, 0};
    for (int i = 0; i < 4; i++) {
        bool fire = false, first = false;
        if (c[dirB[i]]) {
            if (!prevB[dirB[i]]) { fire = first = true; repN[i] = 0; repAt[i] = now + (aHeld ? 280 : 340); }
            else if (now >= repAt[i]) { fire = true; repN[i]++; repAt[i] = now + (aHeld ? 65 : 80); }
        }
        if (!fire) continue;
        if (sel) { if (first) jumpZone(ddx[i], ddy[i]); }
        else if (aHeld) { aChord = true; editFocus(ddx[i], ddy[i], repN[i], false); }
        else { if (bHeld) bChord = true; moveFocus(ddx[i], ddy[i]); }
    }
    memcpy(prevB, c, sizeof(prevB));
}
static void readPad(bool* c) {
    memset(c, 0, NB);
    for (SDL_GameController* g : pads) {
        auto B = [&](SDL_GameControllerButton b) { return SDL_GameControllerGetButton(g, b) != 0; };
        float lx = SDL_GameControllerGetAxis(g, SDL_CONTROLLER_AXIS_LEFTX) / 32767.f;
        float ly = SDL_GameControllerGetAxis(g, SDL_CONTROLLER_AXIS_LEFTY) / 32767.f;
        c[B_UP] |= B(SDL_CONTROLLER_BUTTON_DPAD_UP) || ly < -0.6f;
        c[B_DOWN] |= B(SDL_CONTROLLER_BUTTON_DPAD_DOWN) || ly > 0.6f;
        c[B_LEFT] |= B(SDL_CONTROLLER_BUTTON_DPAD_LEFT) || lx < -0.6f;
        c[B_RIGHT] |= B(SDL_CONTROLLER_BUTTON_DPAD_RIGHT) || lx > 0.6f;
        bool a = B(SDL_CONTROLLER_BUTTON_A), b = B(SDL_CONTROLLER_BUTTON_B);
        bool x = B(SDL_CONTROLLER_BUTTON_X), y = B(SDL_CONTROLLER_BUTTON_Y);
        if (swapAB) std::swap(a, b);
        if (swapXY) std::swap(x, y);
        c[B_A] |= a; c[B_B] |= b; c[B_X] |= x; c[B_Y] |= y;
        c[B_L1] |= B(SDL_CONTROLLER_BUTTON_LEFTSHOULDER);
        c[B_R1] |= B(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER);
        c[B_SEL] |= B(SDL_CONTROLLER_BUTTON_BACK);
        c[B_START] |= B(SDL_CONTROLLER_BUTTON_START);
    }
    const Uint8* k = SDL_GetKeyboardState(nullptr);   // desktop stand-in
    c[B_UP] |= !!k[SDL_SCANCODE_UP]; c[B_DOWN] |= !!k[SDL_SCANCODE_DOWN];
    c[B_LEFT] |= !!k[SDL_SCANCODE_LEFT]; c[B_RIGHT] |= !!k[SDL_SCANCODE_RIGHT];
    c[B_A] |= !!k[SDL_SCANCODE_Z]; c[B_B] |= !!k[SDL_SCANCODE_X];
    c[B_X] |= !!k[SDL_SCANCODE_S]; c[B_Y] |= !!k[SDL_SCANCODE_D];
    c[B_L1] |= !!k[SDL_SCANCODE_Q]; c[B_R1] |= !!k[SDL_SCANCODE_W];
    c[B_SEL] |= !!(k[SDL_SCANCODE_TAB] || k[SDL_SCANCODE_RSHIFT]);
    c[B_START] |= !!k[SDL_SCANCODE_RETURN];
}
static void addPad(int idx) {
    if (!SDL_IsGameController(idx)) return;
    SDL_GameController* c = SDL_GameControllerOpen(idx);
    if (c && std::find(pads.begin(), pads.end(), c) == pads.end()) pads.push_back(c);
}

// ------------------------------------------------------------------ screens
// PTN page: length and speed of the shown voice's note row and mod row
static void drawPtnPage(int v) {
    Pattern& pp = P();
    Uint32 vc = v ? CB : CA;
    for (int sec = 0; sec < 2; sec++) {
        int lane = v * 2 + sec, y = secY(sec);
        T(700, y, 2, sec ? "MOD" : "NOTES", vc);
        SDL_Rect m = lenMR(sec), b = lenBR(sec), pl = lenPR(sec);
        R(m.x, m.y, m.w, m.h, 0x232733);  TC(m.x + m.w / 2, m.y + 9, 3, "-", 0xcfd4e0);
        R(b.x, b.y, b.w, b.h, 0x1a1d26);
        TC(b.x + b.w / 2, b.y + 9, 3, std::to_string(pp.len[lane]), 0xffffff);
        R(pl.x, pl.y, pl.w, pl.h, 0x232733); TC(pl.x + pl.w / 2, pl.y + 9, 3, "+", 0xcfd4e0);
        T(pl.x + pl.w + 12, pl.y + 13, 2, "STEPS", 0x9aa0b0);
        for (int i = 0; i < NSPD; i++) {
            SDL_Rect r = spdR(sec, i);
            bool on = pp.speed[lane] == i;
            R(r.x, r.y, r.w, r.h, on ? vc : 0x232733);
            TC(r.x + r.w / 2, r.y + 13, 2, SPNAME[i], on ? 0x0a0c10 : 0x9aa0b0);
        }
    }
}

static void drawPicker() {
    SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(ren, 6, 8, 12, 200);
    SDL_Rect all{0, 0, SW, SH}; SDL_RenderFillRect(ren, &all);
    SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_NONE);
    SDL_Rect pn = pickPanelR();
    R(pn.x, pn.y, pn.w, pn.h, 0x14171f); O(pn.x, pn.y, pn.w, pn.h, 0x3a4050);
    TC(pn.x + pn.w / 2, pn.y + 16, 3, pickMode == 1 ? "SAVE TO SLOT" : "LOAD FROM SLOT", 0xffffff);
    T(pn.x + pn.w - 16 - 16 * 12, pn.y + 22, 2, "A PICK  B CANCEL", 0x6a7184);
    for (int k = 0; k < NSLOT; k++) {
        SDL_Rect c = pickCell(k);
        bool used = slotBpm[k] >= 0, armed = pickArm == k && SDL_GetTicks() < pickArmUntil;
        R(c.x, c.y, c.w, c.h, armed ? 0x5a2a2a : 0x232733);
        T(c.x + 14, c.y + 12, 4, std::to_string(k + 1), used ? 0xffffff : 0x5a6070);
        if (armed) T(c.x + 14, c.y + 54, 2, "TAP AGAIN", 0xffb0b0);
        else if (used) T(c.x + 14, c.y + 54, 2, std::to_string((int)(slotBpm[k] + 0.5f)) + " BPM", 0x9aa0b0);
        else T(c.x + 14, c.y + 54, 2, "EMPTY", 0x3a4050);
        if (k == curSlot) for (int t = 0; t < 2; t++) O(c.x + t, c.y + t, c.w - 2 * t, c.h - 2 * t, 0xffd84f);   // where you are now
        if (padActive && k == pickSel) for (int t = 0; t < 3; t++) O(c.x - 3 - t, c.y - 3 - t, c.w + 6 + 2 * t, c.h + 6 + 2 * t, 0xffffff);
    }
    SDL_Rect cr = pickCancelR();
    R(cr.x, cr.y, cr.w, cr.h, 0x232733); TC(cr.x + cr.w / 2, cr.y + 18, 2, "CANCEL", 0xcfd4e0);
}

static void drawBottom() {
    R(0, 0, SW, SH, 0x12141a);
    Pattern& pp = P();
    for (int row = 0; row < 8; row++) {
        int p = row / 2, v = p / 2;
        bool mod = p & 1;
        Uint32 vc = v ? CB : CA;
        for (int col = 0; col < 8; col++) {
            int idx = (row & 1) * 8 + col;
            SDL_Rect c = cellR(row, col);
            bool off = idx >= pp.len[p];            // beyond that row's loop length: kept, but dimmed and not played
            R(c.x, c.y, c.w, c.h, off ? 0x0e1015 : ((idx % 4 == 0) ? 0x232733 : 0x1a1d26));
            if (!mod) {
                Step& s = pp.st[v][idx];
                if (s.on) {
                    R(c.x, c.y, c.w, c.h, dim(vc, (0.35f + 0.65f * s.vel) * (off ? 0.35f : 1.f)));
                    T(c.x + 6, c.y + 8, 2, noteName(s.note), 0x0a0c10);
                }
            } else {
                float m = pp.mod[v][modSel[v]][idx];
                if (m > 0) { int h = (int)(m * c.h); R(c.x, c.y + c.h - h, c.w, h, dim(vc, off ? 0.3f : 0.8f)); }
            }
            if (playing && (mod ? playMod[v] : playStep[v]) == idx) R(c.x, c.y, c.w, 5, 0xffffff);
            if (!mod && edV == v && edI == idx) { O(c.x, c.y, c.w, c.h, 0xffffff); O(c.x + 1, c.y + 1, c.w - 2, c.h - 2, 0xffffff); }
        }
    }
    for (int v = 0; v < 2; v++)
        for (int j = 0; j < NMOD; j++) {
            SDL_Rect r = tgtR(v, j);
            bool sel = modSel[v] == j;
            R(r.x, r.y, r.w, r.h, sel ? (v ? CB : CA) : 0x232733);
            TC(r.x + r.w / 2, r.y + 16, 2, PNAME[j + 1], sel ? 0x0a0c10 : 0x9aa0b0);
        }
    bool blink = (SDL_GetTicks() / 250) % 2;
    for (int i = 0; i < NPAT; i++) {
        SDL_Rect r = patR(i);
        Uint32 bg = i == curPat ? 0xe8e8ee : (i == nextPat && blink ? 0x8a90a8 : 0x232733);
        R(r.x, r.y, r.w, r.h, bg);
        TC(r.x + r.w / 2, r.y + 13, 2, std::to_string(i + 1), i == curPat ? 0x0a0c10 : 0x9aa0b0);
    }
    Uint32 sc = selV ? CB : CA;
    for (int v = 0; v < 2; v++) {
        Uint32 tc = v ? CB : CA;
        SDL_Rect r = tabR(v), q = ptnR(v);
        bool kOn = !ptnPage && selV == v, pOn = ptnPage && selV == v;
        R(r.x, r.y, r.w, r.h, kOn ? tc : 0x232733);
        TC(r.x + r.w / 2, r.y + 9, 3, v ? "VOICE B" : "VOICE A", kOn ? 0x0a0c10 : 0x9aa0b0);
        R(q.x, q.y, q.w, q.h, pOn ? tc : 0x232733);
        TC(q.x + q.w / 2, q.y + 8, 2, v ? "PTN B" : "PTN A", pOn ? 0x0a0c10 : 0x9aa0b0);
    }
    if (ptnPage) drawPtnPage(selV);
    else {
        for (int m = 0; m < NWAVE; m++) {          // wave-mode buttons, above the knobs
            SDL_Rect r = waveR(m);
            bool on = waveMode[selV] == m;
            R(r.x, r.y, r.w, r.h, on ? sc : 0x232733);
            TC(r.x + r.w / 2, r.y + 8, 2, WAVENAME[m], on ? 0x0a0c10 : 0x9aa0b0);
        }
        for (int i = 0; i < 6; i++) {
            int cx, cy; knobPos(i, cx, cy);
            if (i == 1) knob(cx, cy, 36, ratioEffective(selV, par[selV][1]), PNAME[1], sc, ratioText(selV, par[selV][1]));
            else knob(cx, cy, 36, par[selV][i], PNAME[i], sc);
        }
    }
    { int cx, cy; knobPos(6, cx, cy); knob(cx, cy, 36, (bpm - 60.f) / 140.f, "BPM", 0xcfd4e0); TC(cx, cy - 7, 2, std::to_string((int)(bpm + 0.5f)), 0xffffff); }
    {   // FM slider: bipolar, centre = off
        T(fmR.x, fmR.y - 18, 2, "FM", 0x9aa0b0);
        if (fabsf(fmPos) > 0.005f)
            TC(fmR.x + fmR.w / 2, fmR.y - 18, 2, fmPos < 0 ? "B>A" : "A>B", fmPos < 0 ? CA : CB);
        else TC(fmR.x + fmR.w / 2, fmR.y - 18, 2, "OFF", 0x6a7184);
        R(fmR.x, fmR.y, fmR.w, fmR.h, 0x1a1d26);
        int mid = fmR.x + fmR.w / 2, tx = fmR.x + (int)((fmPos + 1.f) * 0.5f * (fmR.w - FM_THUMB));
        Uint32 fc = fmPos < 0 ? CA : CB;
        if (fabsf(fmPos) > 0.005f) { int x0 = std::min(mid, tx + FM_THUMB / 2), x1 = std::max(mid, tx + FM_THUMB / 2); R(x0, fmR.y + 12, x1 - x0, fmR.h - 24, dim(fc, 0.55f)); }
        R(mid - 1, fmR.y + 4, 2, fmR.h - 8, 0x5a6070);
        T(fmR.x + 8, fmR.y + 13, 2, "A", CA);
        T(fmR.x + fmR.w - 20, fmR.y + 13, 2, "B", CB);
        R(tx, fmR.y, FM_THUMB, fmR.h, fabsf(fmPos) > 0.005f ? fc : 0xcfd4e0);
        O(fmR.x, fmR.y, fmR.w, fmR.h, 0x3a4050);
    }
    {   // FM TONE: low-passes the cross-FM modulator only
        T(fmToneR.x, fmToneR.y - 18, 2, "FM TONE", 0x9aa0b0);
        R(fmToneR.x, fmToneR.y, fmToneR.w, fmToneR.h, 0x1a1d26);
        R(fmToneR.x, fmToneR.y, (int)(fmToneR.w * fmTone), fmToneR.h, dim(0xcfd4e0, 0.8f));
        O(fmToneR.x, fmToneR.y, fmToneR.w, fmToneR.h, 0x3a4050);
    }
    {   bool on = ratioPure[selV];
        R(pureR.x, pureR.y, pureR.w, pureR.h, on ? (selV ? CB : CA) : 0x232733);
        TC(pureR.x + pureR.w / 2, pureR.y + 6, 2, "PURE", on ? 0x0a0c10 : 0xcfd4e0);
        TC(pureR.x + pureR.w / 2, pureR.y + 23, 2, "RATIO", on ? 0x0a0c10 : 0x9aa0b0);
    }
    R(saveR.x, saveR.y, saveR.w, saveR.h, 0x232733); TC(saveR.x + saveR.w / 2, saveR.y + 15, 2, "SAVE", 0xcfd4e0);
    R(loadR.x, loadR.y, loadR.w, loadR.h, 0x232733); TC(loadR.x + loadR.w / 2, loadR.y + 15, 2, "LOAD", 0xcfd4e0);
    if (recording) {
        uint32_t secs = (uint32_t)(recWr.load() / sr);
        char tb[16]; snprintf(tb, sizeof tb, "%02u:%02u", secs / 60, secs % 60);
        R(recR.x, recR.y, recR.w, recR.h, 0xb02a2a);
        TC(recR.x + recR.w / 2, recR.y + 7, 2, "STOP", 0xffffff);
        TC(recR.x + recR.w / 2, recR.y + 27, 2, tb, 0xffd0d0);
    } else {
        R(recR.x, recR.y, recR.w, recR.h, 0x232733);
        R(recR.x + 12, recR.y + 17, 14, 14, 0xe04040);
        T(recR.x + 34, recR.y + 17, 2, "REC", 0xcfd4e0);
    }
    R(playR.x, playR.y, playR.w, playR.h, playing ? 0x3aa05a : 0x2d6b40);
    TC(playR.x + playR.w / 2, playR.y + 18, 3, playing ? "STOP" : "PLAY", 0xffffff);
    R(randR.x, randR.y, randR.w, randR.h, 0x232733); TC(randR.x + randR.w / 2, randR.y + 16, 2, "RAND", 0xcfd4e0);
    R(clrR.x, clrR.y, clrR.w, clrR.h, 0x232733); TC(clrR.x + clrR.w / 2, clrR.y + 16, 2, "CLEAR", 0xcfd4e0);
    R(octMR.x, octMR.y, octMR.w, octMR.h, 0x232733); TC(octMR.x + 30, octMR.y + 12, 3, "-", 0xcfd4e0);
    R(octPR.x, octPR.y, octPR.w, octPR.h, 0x232733); TC(octPR.x + 30, octPR.y + 12, 3, "+", 0xcfd4e0);
    TC(855, 622, 2, "OCT " + std::to_string(curOct), 0xcfd4e0);   // was 572
    T(700, 666, 2, "VEL", 0x9aa0b0);                               // was 618
    R(velR.x, velR.y, velR.w, velR.h, 0x1a1d26);
    R(velR.x, velR.y, (int)(velR.w * curVel), velR.h, dim(sc, 0.8f));
    O(velR.x, velR.y, velR.w, velR.h, 0x3a4050);
    for (int i = 0; i < 7; i++) {
        SDL_Rect k = keyW(i);
        R(k.x, k.y, k.w, k.h, curNote == 12 * (curOct + 1) + WS[i] ? sc : 0xe8e8ee);
    }
    for (int i = 0; i < 5; i++) {
        SDL_Rect k = keyB(BI[i]);
        R(k.x, k.y, k.w, k.h, curNote == 12 * (curOct + 1) + WS[BI[i]] + 1 ? sc : 0x20222a);
    }
    if (padActive && !pickMode) {
        buildWids();
        const Wid& w = wids[focusIdx()];
        Uint32 rc = aHeld ? 0xff8a3d : 0xffd84f;                 // orange while A is held (editing)
        int n = (w.k == W_CELL || w.k == W_PAT || w.k == W_KEY) ? 3 : 2;
        const SDL_Rect& r = w.draw;
        for (int t = 0; t < n; t++) O(r.x - 2 - t, r.y - 2 - t, r.w + 4 + 2 * t, r.h + 4 + 2 * t, rc);
    }
    if (pickMode) drawPicker();
}

static void drawTop() {
    R(0, 0, SW, SH, 0x0e1015);
    T(30, 22, 4, "FFMM", 0xffffff);
    T(420, 28, 3, playing ? "PLAY" : "STOP", playing ? 0x6fe38f : 0x8890a0);
    char b[32];
    snprintf(b, sizeof b, "PAT %02d", curPat + 1); T(560, 28, 3, b, 0xcfd4e0);
    if (nextPat >= 0) { snprintf(b, sizeof b, "NEXT %02d", nextPat + 1); T(700, 28, 3, b, 0x8a90a8); }
    snprintf(b, sizeof b, "BPM %d", (int)(bpm + 0.5f)); T(880, 28, 3, b, 0xcfd4e0);
    Pattern& pp = P();
    if (SDL_GetTicks() < msgUntil) T(30, 62, 2, msg, 0xffd84f);
    if (curSlot >= 0) T(250, 62, 2, "SLOT " + std::to_string(curSlot + 1), 0x6a7184);
    if (fabsf(fmPos) > 0.005f) {
        char fb[24]; snprintf(fb, sizeof fb, "FM %s %d", fmPos < 0 ? "B>A" : "A>B", (int)(fabsf(fmPos) * 100.f + 0.5f));
        T(700, 62, 2, fb, fmPos < 0 ? CA : CB);
    }
    if (recording && (SDL_GetTicks() / 500) % 2) {
        uint32_t secs = (uint32_t)(recWr.load() / sr);
        char rb[24]; snprintf(rb, sizeof rb, "REC %02u:%02u", secs / 60, secs % 60);
        T(440, 62, 2, rb, 0xff5050);
    }
    for (int v = 0; v < 2; v++) {
        int y0 = v ? 370 : 90;
        Uint32 vc = v ? CB : CA;
        T(30, y0, 3, v ? "VOICE B" : "VOICE A", vc);
        T(200, y0, 3, "LEN " + std::to_string(pp.len[v * 2]) + "  SPD " + SPNAME[pp.speed[v * 2]], 0x9aa0b0);
        for (int i = 0; i < NSTEP; i++) {
            int x = 30 + i * 44;
            bool off = i >= pp.len[v * 2];
            bool head = !off && playing && playStep[v] == i;
            R(x - 3, y0 + 30, 44, 150, off ? 0x0b0d12 : (head ? 0x232a38 : (i % 4 == 0 ? 0x161922 : 0x12151c)));
            Step& s = pp.st[v][i];
            if (s.on) {
                int h = (int)(s.vel * 130);
                R(x, y0 + 40 + (130 - h), 38, h, off ? dim(vc, 0.3f) : vc);
                TC(x + 19, y0 + 182, 2, noteName(s.note), off ? 0x5a6070 : 0xcfd4e0);
            } else R(x, y0 + 164, 38, 4, off ? 0x1a1d26 : 0x2a2f3a);
        }
        T(30, y0 + 204, 2, std::string("MOD ") + PNAME[modSel[v] + 1], 0x9aa0b0);
        T(200, y0 + 204, 2, "LEN " + std::to_string(pp.len[v * 2 + 1]) + "  SPD " + SPNAME[pp.speed[v * 2 + 1]], 0x6a7184);
        for (int i = 0; i < NSTEP; i++) {
            int x = 30 + i * 44;
            bool off = i >= pp.len[v * 2 + 1];
            bool head = !off && playing && playMod[v] == i;
            float m = pp.mod[v][modSel[v]][i];
            R(x, y0 + 224, 38, 36, off ? 0x0b0d12 : (head ? 0x232a38 : 0x161922));
            if (m > 0) { int h = (int)(m * 36); R(x, y0 + 224 + 36 - h, 38, h, dim(vc, off ? 0.3f : 0.8f)); }
        }
        for (int j = 0; j < NPAR; j++) {
            int y = y0 + 30 + j * 36;
            T(770, y, 2, j == 0 ? std::string("MORPH/") + WAVENAME[waveMode[v]]
                         : j == 1 ? std::string("RATIO ") + ratioText(v, vo[v].pr[1]) + (ratioPure[v] ? " PURE" : "")
                         : std::string(PNAME[j]), 0x9aa0b0);
            R(770, y + 16, 230, 8, 0x1a1d26);
            R(770, y + 16, (int)(230 * par[v][j]), 8, dim(vc, 0.5f));
            R(770 + (int)(228 * vo[v].pr[j]), y + 13, 4, 14, 0xffffff);  // live value incl. mod
        }
    }
    R(30, 650, 964, 76, 0x14171f);
    setc(0x6fe38f);
    int px = 0, py = 0;
    for (int x = 0; x < 964; x++) {
        int y = 688 - (int)(scopeBuf[(scopePos + x) & 1023] * 34);
        if (x) SDL_RenderDrawLine(ren, 30 + px, py, 30 + x, y);
        px = x; py = y;
    }
    if (padActive && !pickMode) {
        buildWids();
        const Wid& w = wids[focusIdx()];
        const char* h1 = "";
        switch (w.k) {
        case W_CELL: {
            int v, idx; bool mod; cellInfo(w, v, idx, mod);
            h1 = mod ? "A TOGGLE  HOLD A + UP DOWN: STRENGTH  B CLEAR  SEL+L R: MOD LANE"
                     : "A TOGGLE  HOLD A + PAD: NOTE  A + L R: LEVEL  B CLEAR";
            break;
        }
        case W_PAT: h1 = "A PICK PATTERN  QUEUED TO THE NEXT BAR WHILE PLAYING"; break;
        case W_LANE: h1 = "A PICK WHICH PARAMETER THIS MOD ROW CONTROLS"; break;
        case W_TAB: h1 = "A SHOW THIS VOICE KNOBS"; break;
        case W_PTNTAB: h1 = "A SHOW THIS VOICE LENGTH AND SPEED"; break;
        case W_WAVE: h1 = "A PICK WAVE MODE  HOLD A + PAD: CYCLE MODE"; break;
        case W_FM: h1 = "HOLD A + PAD: MORE FM TOWARD B / A  A CENTRES (OFF)"; break;
        case W_KNOB: case W_BPM: case W_FMTONE: case W_VEL:
            h1 = "HOLD A + UP DOWN: CHANGE  HOLD TO SPEED UP  A + L R: BIG STEPS"; break;
        case W_LENM: case W_LENP: case W_SPD: case W_OCTM: case W_OCTP: h1 = "A SET  HOLD A + PAD: CHANGE"; break;
        case W_KEY: h1 = "A PLAY NOTE  WRITES TO THE SELECTED STEP"; break;
        case W_PURE: h1 = "A TOGGLE PURE RATIOS  RATIO KNOB SNAPS TO SIMPLE FRACTIONS"; break;
        default: h1 = "A PRESS"; break;
        }
        T(30, 734, 2, h1, 0xcfd4e0);
        T(30, 750, 2, "X VOICE  Y PAGE  L R PATTERN  START PLAY  SEL+PAD JUMP  SEL+A SAVE  SEL+B LOAD", 0x6a7184);
    } else {
        T(30, 734, 2, "TOUCH THE BOTTOM SCREEN  OR USE THE PAD: ANY BUTTON SHOWS THE CURSOR", 0x6a7184);
        T(30, 750, 2, "START PLAY  SEL+START QUIT  SPACE AND ESC ON A KEYBOARD", 0x6a7184);
    }
}

// ------------------------------------------------------------------ main
static void initPatterns() {
    Pattern& p = pat[0];
    for (int i : {0, 4, 8, 12}) p.st[0][i] = {true, 36, 0.95f};
    p.st[0][10] = {true, 36, 0.6f};
    for (int i : {2, 6, 10, 14}) p.st[1][i] = {true, 72, 0.7f};
    p.st[1][15] = {true, 76, 0.5f};
    p.mod[0][1][12] = 0.8f;   // AMOUNT accent (mod lane 1 is AMOUNT now)
    p.mod[1][4][14] = 0.6f;   // DECAY accent (mod lane 4 is DECAY now)
    for (int v = 0; v < 2; v++) for (int i = 0; i < NPAR; i++) vo[v].pr[i] = par[v][i];
}

int main(int argc, char** argv) {
    bool full = false, stack = false, side = false, swp = false, native = false;
    const char* shot = nullptr;
    int reqW = 0, reqH = 0;
    bool single = false, dual = false, autoScr = false; int botDisp = -1, topDisp = -1;
    if (getenv("FV_SINGLE") && atoi(getenv("FV_SINGLE")) != 0) single = true;
    if (getenv("FV_DUAL") && atoi(getenv("FV_DUAL")) != 0) dual = true;
    if (getenv("FV_BOTTOM_DISPLAY") && *getenv("FV_BOTTOM_DISPLAY")) botDisp = atoi(getenv("FV_BOTTOM_DISPLAY"));
    if (getenv("FV_TOP_DISPLAY") && *getenv("FV_TOP_DISPLAY")) topDisp = atoi(getenv("FV_TOP_DISPLAY"));
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        if (a == "--fullscreen") full = true;
        else if (a == "--stack") stack = true;
        else if (a == "--side") side = true;
        else if (a == "--window" && i + 1 < argc) { if (sscanf(argv[++i], "%dx%d", &reqW, &reqH) != 2) reqW = reqH = 0; }
        else if (a == "--swap") swp = true;
        else if (a == "--native") native = true;   // exact 2048x768 (or 1024x1536) window, no fullscreen: for the BananaOS panels
        else if (a == "--single") single = true;
        else if (a == "--dual") dual = true;
        else if (a == "--auto") autoScr = true;
        else if (a == "--display" && i + 1 < argc) botDisp = atoi(argv[++i]);
        else if (a == "--top-display" && i + 1 < argc) topDisp = atoi(argv[++i]);
        else if (a == "--shot" && i + 1 < argc) shot = argv[++i];
    }
    // layout: --stack / --side force one; otherwise it follows the window shape (see wantStack) and re-follows on resize
    bool layoutAuto = !stack && !side && !native && !shot;
    stackLayout = stack; swapScreens = swp;
    applyLayout();

    setvbuf(stdout, nullptr, _IOLBF, 0);
    if (getenv("FV_SWAP_AB")) swapAB = atoi(getenv("FV_SWAP_AB")) != 0;
    if (getenv("FV_SWAP_XY")) swapXY = atoi(getenv("FV_SWAP_XY")) != 0;
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMECONTROLLER) != 0) { fprintf(stderr, "SDL_Init: %s\n", SDL_GetError()); return 1; }
    // ---- one screen / two windows / the classic one-surface-two-screens view
    int nDisp = std::max(1, SDL_GetNumVideoDisplays());
    if (native) { single = dual = autoScr = false; }
    if (shot) { dual = false; autoScr = false; }
    if (autoScr && !single && !dual) { if (nDisp >= 2) dual = true; else single = true; }
    if (dual && nDisp < 2) { printf("ffmm: --dual needs 2 displays, SDL sees %d: falling back to single (bottom screen only)\n", nDisp); dual = false; single = true; }
    if (single) dual = false;
    int bd = botDisp >= 0 ? botDisp : (nDisp >= 2 ? 1 : 0);
    if (bd >= nDisp) bd = nDisp - 1;
    int td = topDisp >= 0 ? topDisp : (bd == 0 ? 1 : 0);
    if (td >= nDisp || td == bd) td = (bd == 0 && nDisp > 1) ? 1 : 0;
    if (single || dual) { oneSurf = true; layoutAuto = false; applyLayout(); }
    int ww = (shot || full || native) ? winW : winW / 2, wh = (shot || full || native) ? winH : winH / 2;
    if (reqW > 0 && reqH > 0) { ww = reqW; wh = reqH; }
    // never ask for a window bigger than the display (a 2048-wide window on a 640x480 screen is unusable)
    if (!native && !(reqW > 0)) {
        SDL_Rect db{};
        if (SDL_GetDisplayBounds((single || dual) ? bd : 0, &db) == 0 && db.w > 0 && db.h > 0) { ww = std::min(ww, db.w); wh = std::min(wh, db.h); }
    }
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");   // linear filtering when the surface is scaled down/up
    int wpos = (single || dual) ? SDL_WINDOWPOS_CENTERED_DISPLAY(bd) : SDL_WINDOWPOS_CENTERED;
    SDL_Window* win = SDL_CreateWindow("ffmm", wpos, wpos, ww, wh,
                                       (native ? 0 : SDL_WINDOW_RESIZABLE) | (full ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0));
    if (!win) { fprintf(stderr, "window: %s\n", SDL_GetError()); return 1; }
    // SDL_RENDER_DRIVER=software (set by the launcher) picks the CPU renderer
    ren = SDL_CreateRenderer(win, -1, getenv("SDL_RENDER_DRIVER") ? 0 : (SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC));
    if (!ren) ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_SOFTWARE);
    if (!ren) { fprintf(stderr, "renderer: %s\n", SDL_GetError()); return 1; }
    {   // choose the layout from the real window shape, then set up the offscreen surface
        int aw = 0, ah = 0; SDL_GetRendererOutputSize(ren, &aw, &ah);
        if (layoutAuto && aw > 0 && ah > 0) { stackLayout = wantStack(aw, ah); applyLayout(); }
        updateTarget();
    }

    // what the launcher's log.txt should say, so a bad display or pad can be diagnosed from it
    printf("ffmm: video driver=%s displays=%d\n", SDL_GetCurrentVideoDriver(), SDL_GetNumVideoDisplays());
    for (int i = 0; i < SDL_GetNumVideoDisplays(); i++) {
        SDL_Rect r{};
        SDL_GetDisplayBounds(i, &r);
        printf("  display %d: %dx%d at %d,%d\n", i, r.w, r.h, r.x, r.y);
    }
    { int aw = 0, ah = 0; SDL_GetWindowSize(win, &aw, &ah); SDL_RendererInfo ri{};
      printf("  window %dx%d, surface %dx%d (%s), renderer=%s\n", aw, ah, winW, winH, oneSurf ? "single screen" : stackLayout ? "stacked" : "side-by-side", SDL_GetRendererInfo(ren, &ri) == 0 ? ri.name : "?"); }
    printf("  mode: %s (displays=%d, touch screen on display %d%s)\n", dual ? "DUAL windows" : single ? "SINGLE (bottom screen only)" : "one surface, both screens",
           nDisp, (single || dual) ? bd : 0, dual ? ", top screen on the other" : "");
    if (dual) {
        SDL_Window* w2 = SDL_CreateWindow("ffmm top", SDL_WINDOWPOS_CENTERED_DISPLAY(td), SDL_WINDOWPOS_CENTERED_DISPLAY(td), ww, wh,
                                          SDL_WINDOW_RESIZABLE | (full ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0));
        SDL_Renderer* r2 = w2 ? SDL_CreateRenderer(w2, -1, getenv("SDL_RENDER_DRIVER") ? 0 : SDL_RENDERER_ACCELERATED) : nullptr;   // vsync on the touch window only
        if (w2 && !r2) r2 = SDL_CreateRenderer(w2, -1, SDL_RENDERER_SOFTWARE);
        if (!w2 || !r2) {
            printf("ffmm: could not open the top-screen window on display %d (%s): continuing with the bottom screen only\n", td, SDL_GetError());
            if (r2) SDL_DestroyRenderer(r2);
            if (w2) SDL_DestroyWindow(w2);
            dual = false; single = true;
        } else {
            View b; b.win = win; b.rn = ren; b.top = false;
            View t; t.win = w2; t.rn = r2; t.top = true;
            views.push_back(b); views.push_back(t);
            for (auto& v : views) updateView(v);
            printf("  dual: touch window on display %d, top window on display %d\n", bd, td);
        }
    }
    {
        const char* gc = getenv("FV_GCDB");
        std::string gp = gc && *gc ? gc : "gamecontrollerdb.txt";
        if (!(gc && *gc)) {                                  // default: next to the executable, whatever the cwd is
            char* bp = SDL_GetBasePath();
            if (bp) { std::string alt = std::string(bp) + "gamecontrollerdb.txt"; SDL_free(bp); if (access(alt.c_str(), R_OK) == 0) gp = alt; }
        }
        printf("  controller mappings loaded from %s: %d\n", gp.c_str(), SDL_GameControllerAddMappingsFromFile(gp.c_str()));
    }
    for (int i = 0; i < SDL_NumJoysticks(); i++) {
        char guid[64];
        SDL_JoystickGetGUIDString(SDL_JoystickGetDeviceGUID(i), guid, sizeof guid);
        printf("  joystick %d: %s guid=%s game-controller=%d\n", i, SDL_JoystickNameForIndex(i), guid, SDL_IsGameController(i));
        addPad(i);
    }
    if (pads.empty()) printf("  no usable game controller: touch + keyboard only (put a gamecontrollerdb.txt next to the app)\n");
    if (!ensureAudio()) printf("audio: starting silent, will retry on PLAY and every second\n");

    initPatterns();
    {
        const char* sp = getenv("FV_SAVE");
        char* bp = SDL_GetBasePath();               // next to the executable (the launcher cd's there too)
        std::string base = bp ? bp : "./";
        if (bp) SDL_free(bp);
        savePath = (sp && *sp) ? std::string(sp) : base + "ffmm.sav";
        const char* rd = getenv("FV_REC_DIR");
        recDir = (rd && *rd) ? std::string(rd) : base + "recordings";
        if (recDir.back() != '/') recDir += '/';
        printf("  save file: %s   recordings: %s\n", savePath.c_str(), recDir.c_str());
        if (!shot || (sp && *sp)) {
            int k = readMeta(); if (k < 0) k = 0;                 // last-used slot (slot 1 if there is no note of one)
            bool ok = loadFile(slotPath(k));
            curSlot = ok ? k : -1;
            printf("  slot %d %s\n", k + 1, ok ? "loaded" : "not found (starting with the demo pattern)");
        }
    }
    if (shot) playing = true;

    bool run = true, relayout = false;
    int frames = 0;
    while (run) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            switch (e.type) {
            case SDL_QUIT: run = false; break;
            case SDL_CONTROLLERDEVICEADDED: addPad(e.cdevice.which); break;
            case SDL_CONTROLLERDEVICEREMOVED: {
                SDL_GameController* c = SDL_GameControllerFromInstanceID(e.cdevice.which);
                pads.erase(std::remove(pads.begin(), pads.end(), c), pads.end());
                if (c) SDL_GameControllerClose(c);
                break;
            }
            case SDL_KEYDOWN:
                if (e.key.keysym.sym == SDLK_ESCAPE) { if (pickMode) pickClose(); else run = false; }
                else if (e.key.keysym.sym == SDLK_SPACE && !e.key.repeat) togglePlay();
                else if (e.key.keysym.sym == SDLK_r && !e.key.repeat) toggleRec();
                else if (e.key.keysym.sym == SDLK_F5 && !e.key.repeat) doSave();
                else if (e.key.keysym.sym == SDLK_F9 && !e.key.repeat) doLoad();
                else if (e.key.keysym.sym == SDLK_F2 && !e.key.repeat && !oneSurf) { stackLayout = !stackLayout; layoutAuto = false; applyLayout(); relayout = true; grabs.clear(); }
                break;
            case SDL_WINDOWEVENT:
                if (e.window.event == SDL_WINDOWEVENT_SIZE_CHANGED || e.window.event == SDL_WINDOWEVENT_RESIZED || e.window.event == SDL_WINDOWEVENT_DISPLAY_CHANGED) relayout = true;
                break;
            case SDL_FINGERDOWN: case SDL_FINGERMOTION: case SDL_FINGERUP: {
                float sx, sy;
                if (dual) mapView(views[0], e.tfinger.x * views[0].pW, e.tfinger.y * views[0].pH, sx, sy);
                else mapPtr(e.tfinger.x * winPtW, e.tfinger.y * winPtH, sx, sy);
                if (e.type == SDL_FINGERDOWN) ptrDown(e.tfinger.fingerId, sx, sy);
                else if (e.type == SDL_FINGERMOTION) ptrMove(e.tfinger.fingerId, sx, sy);
                else ptrUp(e.tfinger.fingerId);
                break;
            }
            case SDL_MOUSEBUTTONDOWN:
                if (e.button.which != SDL_TOUCH_MOUSEID && e.button.button == SDL_BUTTON_LEFT) { float sx, sy; if (dual) { if (e.button.windowID != SDL_GetWindowID(views[0].win)) break; mapView(views[0], (float)e.button.x, (float)e.button.y, sx, sy); } else mapPtr((float)e.button.x, (float)e.button.y, sx, sy); ptrDown(-1, sx, sy); }
                break;
            case SDL_MOUSEMOTION:
                if (e.motion.which != SDL_TOUCH_MOUSEID && (e.motion.state & SDL_BUTTON_LMASK)) { float sx, sy; if (dual) { if (e.motion.windowID != SDL_GetWindowID(views[0].win)) break; mapView(views[0], (float)e.motion.x, (float)e.motion.y, sx, sy); } else mapPtr((float)e.motion.x, (float)e.motion.y, sx, sy); ptrMove(-1, sx, sy); }
                break;
            case SDL_MOUSEBUTTONUP:
                if (e.button.which != SDL_TOUCH_MOUSEID && e.button.button == SDL_BUTTON_LEFT) ptrUp(-1);
                break;
            }
        }
        { bool cur[NB]; readPad(cur); padStep(cur, SDL_GetTicks()); }
        if (!dev && SDL_GetTicks() >= nextAudioTry) {
            nextAudioTry = SDL_GetTicks() + 1000;
            ensureAudio();
        }
        if (quitReq) run = false;
        if (relayout) {
            relayout = false;
            int aw = 0, ah = 0; SDL_GetRendererOutputSize(ren, &aw, &ah);
            if (layoutAuto && aw > 0 && ah > 0) { bool st = wantStack(aw, ah); if (st != stackLayout) { stackLayout = st; applyLayout(); grabs.clear(); } }
            updateTarget();
            for (auto& v : views) updateView(v);
        }
        if (recording && recErr.load()) stopRec(true);    // disk full / unwritable: stop rather than pretend
        if (dual) {                                   // two windows: each draws one 1024x768 screen, letterboxed to its display
            for (auto& v : views) {
                ren = v.rn;
                SDL_SetRenderTarget(ren, v.tex);
                SDL_RenderSetViewport(ren, nullptr);
                setc(0x000000); SDL_RenderClear(ren);
                SDL_Rect full1{0, 0, SW, SH};
                SDL_RenderSetViewport(ren, &full1);
                if (v.top) drawTop(); else drawBottom();
                SDL_RenderSetViewport(ren, nullptr);
                SDL_SetRenderTarget(ren, nullptr);
                setc(0x000000); SDL_RenderClear(ren);
                SDL_RenderCopy(ren, v.tex, nullptr, &v.dst);
                SDL_RenderPresent(ren);
            }
            ren = views[0].rn;
        } else {
        if (!directDraw && !surf) updateTarget();
        if (!directDraw) SDL_SetRenderTarget(ren, surf);
        SDL_RenderSetViewport(ren, nullptr);
        setc(0x000000);
        SDL_RenderClear(ren);
        if (!oneSurf) { SDL_RenderSetViewport(ren, &topR); drawTop(); }
        SDL_RenderSetViewport(ren, &botR); drawBottom();
        SDL_RenderSetViewport(ren, nullptr);
        if (shot && ++frames == 120) {      // grab the surface itself, before it is scaled into the window
            SDL_Surface* s = SDL_CreateRGBSurfaceWithFormat(0, winW, winH, 32, SDL_PIXELFORMAT_ARGB8888);
            SDL_RenderReadPixels(ren, nullptr, SDL_PIXELFORMAT_ARGB8888, s->pixels, s->pitch);
            SDL_SaveBMP(s, shot);
            SDL_FreeSurface(s);
            run = false;
        }
        if (!directDraw) {
            SDL_SetRenderTarget(ren, nullptr);
            setc(0x000000);
            SDL_RenderClear(ren);
            SDL_RenderCopy(ren, surf, nullptr, &dstR);
        }
        SDL_RenderPresent(ren);
        }
        SDL_Delay(4);
    }
    stopRec();                                        // finalize the WAV header if we quit mid-recording
    if (!shot && getenv("FV_AUTOSAVE") && atoi(getenv("FV_AUTOSAVE")) != 0) printf("autosave on exit: %s\n", saveFile(slotPath(curSlot >= 0 ? curSlot : 0)) ? "ok" : "FAILED");
    if (dev) SDL_CloseAudioDevice(dev);
    if (surf) SDL_DestroyTexture(surf);
    if (dual && views.size() == 2) { SDL_DestroyTexture(views[0].tex); SDL_DestroyTexture(views[1].tex); SDL_DestroyRenderer(views[1].rn); SDL_DestroyWindow(views[1].win); }
    SDL_DestroyRenderer(ren); SDL_DestroyWindow(win); SDL_Quit();
    return 0;
}
